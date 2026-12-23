#include "spark3d/kernel/face_pattern.hpp"

#include "solid_helpers.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <Bnd_Box.hxx>
#include <NCollection_List.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax3.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>

namespace spark3d::kernel {
namespace {

constexpr double kPi = std::numbers::pi;

/// A place on the face by the lengths along it, from its middle.
class FaceMap {
public:
    explicit FaceMap(const TopoDS_Face& face) : surface_(face), inside_(face, 1.0e-6), turned_(face.Orientation() == TopAbs_REVERSED) {
        BRepTools::UVBounds(face, u0_, u1_, v0_, v1_);
        const double middle = 0.5 * (u0_ + u1_);
        up_ = Lengths([&](double v) { return Slope(middle, v, false); }, v0_, v1_);
        const auto across = Lengths([&](double u) { return Slope(u, 0.5 * (v0_ + v1_), true); }, u0_, u1_);
        halfAcross_ = 0.5 * across.back();
        halfUp_ = 0.5 * up_.back();
        closed_ = surface_.IsUPeriodic() && u1_ - u0_ > surface_.UPeriod() - 1.0e-6;
        const auto type = surface_.GetType();
        isEven_ = type == GeomAbs_Plane || type == GeomAbs_Cylinder; // A length is the same number of u everywhere.
        // Rows of a cone or a ball can be longer than the one in the middle.
        reach_ = halfAcross_;
        for (int i = 0; i <= 8 && !isEven_; ++i) {
            const double v = v0_ + (v1_ - v0_) * i / 8.0;
            reach_ = std::max(reach_, 0.5 * Lengths([&](double u) { return Slope(u, v, true); }, u0_, u1_).back());
        }
    }

    struct Row {
        double v = 0.0;
        std::vector<double> lengths; // Empty where a length is the same number of u everywhere
        double scale = 0.0;
    };
    [[nodiscard]] std::optional<Row> RowAt(double up) const {
        const double at = up + halfUp_;
        if (at < 0.0 || at > up_.back()) {
            return std::nullopt;
        }
        Row row;
        row.v = Find(up_, at, v0_, v1_);
        if (isEven_) {
            row.scale = (u1_ - u0_) / (2.0 * halfAcross_);
        } else {
            row.lengths = Lengths([&](double u) { return Slope(u, row.v, true); }, u0_, u1_);
        }
        return row;
    }
    [[nodiscard]] std::optional<gp_Pnt2d> At(const Row& row, double across) const {
        double u = 0.0;
        if (row.lengths.empty()) {
            u = 0.5 * (u0_ + u1_) + across * row.scale;
        } else {
            const double at = across + 0.5 * row.lengths.back();
            if (at < 0.0 || at > row.lengths.back() || row.lengths.back() < 1.0e-9) {
                return std::nullopt;
            }
            u = Find(row.lengths, at, u0_, u1_);
        }
        if (u < u0_ - 1.0e-9 || u > u1_ + 1.0e-9) {
            return std::nullopt;
        }
        const gp_Pnt2d p(u, row.v);
        return inside_.Perform(p) == TopAbs_IN ? std::optional(p) : std::nullopt;
    }
    /// Fails at the tip of a cone.
    [[nodiscard]] std::optional<PatternSpot> SpotAt(const gp_Pnt2d& uv) const {
        gp_Pnt p;
        gp_Vec du;
        gp_Vec dv;
        surface_.D1(uv.X(), uv.Y(), p, du, dv);
        gp_Vec normal = du.Crossed(dv);
        if (normal.Magnitude() < 1.0e-12 || du.Magnitude() < 1.0e-12) {
            return std::nullopt;
        }
        normal.Normalize();
        du.Normalize();
        if (turned_) {
            normal.Reverse();
        }
        return PatternSpot{{p.X(), p.Y(), p.Z()}, {normal.X(), normal.Y(), normal.Z()}, {du.X(), du.Y(), du.Z()}, 0.0};
    }

    [[nodiscard]] double Reach() const { return reach_; }
    [[nodiscard]] double HalfUp() const { return halfUp_; }
    /// The length around a face that closes on itself, or 0.
    [[nodiscard]] double Around() const { return closed_ && isEven_ ? 2.0 * halfAcross_ : 0.0; }
    [[nodiscard]] bool IsFlat() const { return surface_.GetType() == GeomAbs_Plane; }

private:
    static constexpr int kSteps = 120;
    [[nodiscard]] double Slope(double u, double v, bool alongU) const {
        gp_Pnt p;
        gp_Vec du;
        gp_Vec dv;
        surface_.D1(u, v, p, du, dv);
        return alongU ? du.Magnitude() : dv.Magnitude();
    }
    template <typename Slope> static std::vector<double> Lengths(const Slope& slope, double from, double to) {
        std::vector<double> sum{0.0};
        const double step = (to - from) / kSteps;
        for (int i = 0; i < kSteps; ++i) {
            sum.push_back(sum.back() + step * slope(from + (i + 0.5) * step));
        }
        return sum;
    }
    static double Find(const std::vector<double>& lengths, double at, double from, double to) {
        const auto next = std::upper_bound(lengths.begin(), lengths.end() - 1, at);
        const auto i = static_cast<double>(std::max<std::ptrdiff_t>(0, next - lengths.begin() - 1));
        const double low = lengths[static_cast<std::size_t>(i)], high = *next;
        return from + (to - from) * (i + (high > low ? (at - low) / (high - low) : 0.0)) / kSteps;
    }

    BRepAdaptor_Surface surface_;
    mutable BRepTopAdaptor_FClass2d inside_;
    bool turned_;
    double u0_ = 0.0, u1_ = 0.0, v0_ = 0.0, v1_ = 0.0;
    std::vector<double> up_;
    double halfAcross_ = 0.0, halfUp_ = 0.0, reach_ = 0.0;
    bool closed_ = false, isEven_ = false;
};

/// The places of a layout around the middle, until all of a circle with radius `reach` is full.
std::vector<Vec2> Places(const FacePattern& s, double reach, double around) {
    std::vector<Vec2> out;
    const double rowStep = s.rowSpacing > 0.0 ? s.rowSpacing : s.spacing;
    // Around a whole cylinder, the rows have to meet their own start.
    const auto fitted = [&](double period) {
        return around > 0.0 && std::abs(std::remainder(s.turnDeg, 180.0)) < 1.0e-6 ? around / std::max(1.0, std::round(around / period)) : period;
    };
    const auto grid = [&](double du, double dv, const std::vector<Vec2>& cell) {
        // As numbers that cannot overflow first
        if (!(4.0 * (reach / du + 2.0) * (reach / dv + 2.0) * static_cast<double>(cell.size()) <= 40.0 * kMostPatternSpots)) {
            return;
        }
        const int across = static_cast<int>(reach / du) + 2, up = static_cast<int>(reach / dv) + 2;
        for (int j = -up; j <= up; ++j) {
            for (const auto& c : cell) {
                for (int i = -across; i <= across; ++i) {
                    out.push_back({(i + c.u) * du, (j + c.v) * dv});
                }
            }
        }
    };
    switch (s.layout) {
    case PatternLayout::Rectangular: grid(fitted(s.spacing), rowStep, {{0.0, 0.0}}); break;
    case PatternLayout::Triangular: grid(fitted(s.spacing), s.spacing * std::numbers::sqrt3, {{0.0, 0.0}, {0.5, 0.5}}); break;
    case PatternLayout::Honeycomb:
        grid(fitted(s.spacing * std::numbers::sqrt3), 3.0 * s.spacing, {{0.0, -1.0 / 3.0}, {0.5, -1.0 / 6.0}, {0.5, 1.0 / 6.0}, {0.0, 1.0 / 3.0}});
        break;
    case PatternLayout::Rings:
    case PatternLayout::Spokes: {
        const bool rings = s.layout == PatternLayout::Rings;
        if (rings) {
            out.push_back({0.0, 0.0});
        }
        for (int k = 1; k * rowStep <= reach && out.size() < 40u * kMostPatternSpots; ++k) {
            const double radius = k * rowStep;
            const double inRing = 2.0 * kPi * radius / s.spacing + 1.0e-6;
            if (rings && !(inRing <= 40.0 * kMostPatternSpots)) {
                return {};
            }
            const int count = rings ? std::max(3, static_cast<int>(inRing)) : s.spokes;
            for (int i = 0; i < count; ++i) {
                const double angle = 2.0 * kPi * i / count;
                out.push_back({radius * std::cos(angle), radius * std::sin(angle)});
            }
        }
        break;
    }
    }
    return out;
}

/// From the middle of an object to its sides, and to its corners, for a size of 1.
constexpr double kInside = 0.5;
double Outside(PatternObject object) {
    return object == PatternObject::Box ? 0.5 * std::numbers::sqrt2 : object == PatternObject::Hexagon ? 1.0 / std::numbers::sqrt3 : 0.5;
}

/// The border of the face as short lines, without the seam of a face that closes on itself.
std::vector<std::vector<gp_Pnt>> BorderOf(const TopoDS_Face& face) {
    std::vector<std::vector<gp_Pnt>> out;
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        if (BRep_Tool::Degenerated(edge) || BRep_Tool::IsClosed(edge, face)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        const int steps = curve.GetType() == GeomAbs_Line ? 1 : 64;
        std::vector<gp_Pnt> line;
        for (int k = 0; k <= steps; ++k) {
            line.push_back(curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * k / steps));
        }
        out.push_back(std::move(line));
    }
    return out;
}

double DistanceToBorder(const std::vector<std::vector<gp_Pnt>>& border, const Vec3& at) {
    const gp_Pnt p = ToPoint(at);
    double least = 1.0e100;
    for (const auto& line : border) {
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            const gp_Vec along(line[i], line[i + 1]), to(line[i], p);
            const double length = along.SquareMagnitude();
            const double t = length > 0.0 ? std::clamp(to.Dot(along) / length, 0.0, 1.0) : 0.0;
            least = std::min(least, p.SquareDistance(line[i].Translated(along * t)));
        }
    }
    return std::sqrt(least);
}

/// The object around the origin. It reaches from `low` to `high`, and at height 0 it has its size.
TopoDS_Shape ObjectOf(const FacePattern& s, double size, double low, double high) {
    const double radius = 0.5 * size;
    const gp_Ax2 base(gp_Pnt(0, 0, low), gp::DZ());
    const double height = high - low;
    switch (s.object) {
    case PatternObject::Dome: {
        // A part of a ball that is `height` high above the face, or as deep below it.
        const bool cut = s.result == PatternResult::Cut;
        const double wanted = s.height > 0.0 ? std::min(s.height, radius) : radius;
        const double ball = (radius * radius + wanted * wanted) / (2.0 * wanted);
        const double past = std::min(cut ? high : -low, ball * 0.9); // On the other side of the face
        const double middle = wanted - ball; // Its height over the face, for a raised one
        const double from = std::asin(std::clamp((-past - middle) / ball, -1.0, 1.0));
        const gp_Ax2 axes(gp_Pnt(0, 0, cut ? -middle : middle), cut ? -gp::DZ() : gp::DZ());
        return BRepPrimAPI_MakeSphere(axes, ball, from, 0.5 * kPi).Shape();
    }
    case PatternObject::Cylinder: return BRepPrimAPI_MakeCylinder(base, radius, height).Shape();
    case PatternObject::Cone: {
        constexpr double kNarrow = 0.4;
        const double slope = radius * (1.0 - kNarrow) / std::max(s.result == PatternResult::Cut ? -low : high, 1.0e-9);
        const double sign = s.result == PatternResult::Cut ? 1.0 : -1.0;
        return BRepPrimAPI_MakeCone(base, radius + sign * slope * low, radius + sign * slope * high, height).Shape();
    }
    case PatternObject::Box:
    case PatternObject::Hexagon: {
        const int corners = s.object == PatternObject::Box ? 4 : 6;
        const double reach = size * Outside(s.object), first = kPi / corners;
        BRepBuilderAPI_MakePolygon outline;
        for (int i = 0; i < corners; ++i) {
            const double angle = first + 2.0 * kPi * i / corners;
            outline.Add(gp_Pnt(reach * std::cos(angle), reach * std::sin(angle), low));
        }
        outline.Close();
        return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(outline.Wire(), true).Face(), gp_Vec(0, 0, height)).Shape();
    }
    }
    return {};
}

std::string ProblemOf(const FacePattern& s) {
    if (!(s.startSize > 0.0) || !(s.endSize > 0.0)) {
        return "Enter sizes above 0";
    }
    if (!(s.spacing > 0.0) || s.rowSpacing < 0.0) {
        return "Enter a spacing above 0";
    }
    if (!(s.spread > 0.0) || s.margin < 0.0 || s.height < 0.0) {
        return "Enter numbers above 0";
    }
    if (s.height == 0.0 && s.result != PatternResult::Cut && s.object != PatternObject::Dome) {
        return "Enter a height above 0";
    }
    if (s.layout == PatternLayout::Spokes && (s.spokes < 1 || s.spokes > 360)) {
        return "Enter 1 to 360 spokes";
    }
    return {};
}

std::optional<TopoDS_Face> FaceOf(const Shape& body, int face) {
    const ShapeMap faces = SubShapes(UnwrapShape(body), TopAbs_FACE);
    if (face < 0 || face >= faces.Extent()) {
        return std::nullopt;
    }
    return TopoDS::Face(faces.FindKey(face + 1));
}

} // namespace

Result<std::vector<PatternSpot>> PlanFacePattern(const Shape& body, int faceIndex, const FacePattern& s) {
    using Out = Result<std::vector<PatternSpot>>;
    if (const auto problem = ProblemOf(s); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto face = FaceOf(body, faceIndex);
    if (!face) {
        return Out::Failure("Select a face");
    }
    return Guarded("The pattern does not fit this face", [&]() {
        const FaceMap map(*face);
        const double reach = std::hypot(map.Reach(), map.HalfUp()) + std::hypot(s.shiftU, s.shiftV);
        const auto places = Places(s, reach, map.Around());
        if (places.empty()) {
            return Out::Failure("There would be too many objects. Enter a larger spacing");
        }
        const double turn = s.turnDeg * kPi / 180.0, c = std::cos(turn), sn = std::sin(turn);
        struct Found {
            PatternSpot spot;
            Vec2 place;
        };
        std::vector<Found> found;
        // Rows of one height share their lengths.
        std::optional<FaceMap::Row> row;
        double rowHeight = 1.0e100;
        for (const auto& p : places) {
            const double across = p.u * c - p.v * sn + s.shiftU, up = p.u * sn + p.v * c + s.shiftV;
            if (const double around = map.Around(); around > 0.0 && (across < -0.5 * around - 1.0e-9 || across >= 0.5 * around - 1.0e-9)) {
                continue; // Once around is enough.
            }
            if (std::abs(up - rowHeight) > 1.0e-9) {
                rowHeight = up;
                row = map.RowAt(up);
            }
            const auto uv = row ? map.At(*row, across) : std::nullopt;
            const auto spot = uv ? map.SpotAt(*uv) : std::nullopt;
            if (!spot) {
                continue;
            }
            found.push_back({*spot, p});
            if (found.size() > static_cast<std::size_t>(kMostPatternSpots)) {
                return Out::Failure("There would be more than " + std::to_string(kMostPatternSpots) + " objects. Enter a larger spacing");
            }
        }
        if (found.empty()) {
            return Out::Failure("No object fits on this face");
        }

        const auto measure = [&](const Vec2& p) {
            return s.growth == PatternGrowth::Across ? p.u : s.growth == PatternGrowth::Upward ? p.v : std::hypot(p.u, p.v);
        };
        double least = measure(found.front().place), most = least;
        for (const auto& f : found) {
            least = std::min(least, measure(f.place));
            most = std::max(most, measure(f.place));
        }
        const bool returns = map.Around() > 0.0 && s.growth == PatternGrowth::Across;
        const auto border = BorderOf(*face);
        const auto middle = map.IsFlat() || !s.parallel ? std::nullopt : std::optional(found[found.size() / 2].spot);
        std::vector<PatternSpot> out;
        for (auto& [spot, place] : found) {
            double part = most - least > 1.0e-9 ? (measure(place) - least) / (most - least) : 0.0;
            if (returns) { // Around a cylinder, it grows and shrinks again.
                part = 1.0 - std::abs(2.0 * part - 1.0);
            }
            spot.size = s.startSize + (s.endSize - s.startSize) * std::pow(part, s.spread);
            const double free = s.margin + (s.whole ? spot.size * Outside(s.object) : 0.0);
            if (free > 0.0 && DistanceToBorder(border, spot.at) < free - 1.0e-7) {
                continue;
            }
            if (middle) {
                spot.out = middle->out;
                spot.along = middle->along;
            }
            const gp_Vec along = ToVector(spot.along).Rotated(gp_Ax1(gp::Origin(), ToDirection(spot.out)), turn);
            spot.along = {along.X(), along.Y(), along.Z()};
            out.push_back(spot);
        }
        if (out.empty()) {
            return Out::Failure("No object fits between the borders of this face");
        }
        // Rows on a ball or cone get closer together where the face gets narrower. There, some are left out.
        const bool thins = !map.IsFlat() && map.Around() == 0.0 && s.spacing > std::max(s.startSize, s.endSize);
        std::vector<PatternSpot> apart;
        for (const auto& spot : out) {
            const bool overlaps = std::any_of(apart.begin(), apart.end(), [&](const PatternSpot& other) {
                const double free = (spot.size + other.size) * kInside - 1.0e-6;
                return ToPoint(spot.at).SquareDistance(ToPoint(other.at)) < free * free;
            });
            if (overlaps && !thins) {
                return Out::Failure("The objects overlap. Enter a larger spacing or smaller sizes");
            }
            if (!overlaps) {
                apart.push_back(spot);
            }
        }
        return Out::Success(std::move(apart));
    });
}

Result<Shape> MakeFacePattern(const Shape& body, int faceIndex, const FacePattern& s) {
    using Out = Result<Shape>;
    const auto spots = PlanFacePattern(body, faceIndex, s);
    if (!spots) {
        return Out::Failure(spots.error);
    }
    return Guarded("The pattern could not be made", [&]() {
        const TopoDS_Shape& shape = UnwrapShape(body);
        const bool flat = BRepAdaptor_Surface(*FaceOf(body, faceIndex)).GetType() == GeomAbs_Plane;
        Bnd_Box box;
        BRepBndLib::Add(shape, box);
        const double all = std::sqrt(box.SquareExtent());
        const bool cut = s.result == PatternResult::Cut;
        NCollection_List<TopoDS_Shape> tools;
        TopoDS_Compound together;
        const BRep_Builder builder;
        builder.MakeCompound(together);
        for (const auto& spot : spots.value) {
            // The objects start on the other side of the face, so that a curved face leaves no gap.
            const double past = s.result == PatternResult::Separate && flat ? 0.0 : spot.size * (flat ? 0.05 : 0.5);
            const double deep = s.height > 0.0 ? s.height : s.object == PatternObject::Dome ? 0.5 * spot.size : all;
            TopoDS_Shape object = ObjectOf(s, spot.size, cut ? -deep : -past, cut ? past : deep);
            gp_Trsf place;
            place.SetTransformation(gp_Ax3(ToPoint(spot.at), ToDirection(spot.out), ToDirection(spot.along)), gp_Ax3(gp::XOY()));
            object.Move(TopLoc_Location(place));
            tools.Append(object);
            builder.Add(together, object);
        }
        if (s.result == PatternResult::Separate) {
            return Out::Success(WrapShape(together));
        }
        NCollection_List<TopoDS_Shape> bodies;
        bodies.Append(CopyOf(shape));
        const auto run = [&](auto& operation) {
            operation.SetArguments(bodies);
            operation.SetTools(tools);
            operation.SetRunParallel(false); // The same result every time
            operation.SetNonDestructive(true);
            operation.Build();
            return operation.IsDone() && !operation.HasErrors() ? Checked(operation.Shape(), "The pattern breaks the body. Try other sizes")
                                                               : Out::Failure("The pattern could not be made. Try other sizes");
        };
        if (cut) {
            BRepAlgoAPI_Cut operation;
            return run(operation);
        }
        BRepAlgoAPI_Fuse operation;
        return run(operation);
    });
}

} // namespace spark3d::kernel
