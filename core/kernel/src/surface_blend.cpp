#include "spark3d/kernel/surface_blend.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "surface_jet.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <BSplCLib.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxSurface.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using Poles = std::vector<gp_Pnt>;

constexpr double kExact = 1.0e-5;  // How closely a new surface keeps to what it should be, in mm
constexpr double kSewing = 1.0e-4;
constexpr double kStraight = 1.0e-3; // Edges that turn less than this, in radians, follow on smoothly
constexpr int kSkinDegree = 5;
constexpr int kMostSpans = 512;

// --- A surface through curves that lie side by side ---

/// The knots across the curves. All curves of one surface share them.
struct AcrossKnots {
    int degree = 1;
    std::vector<double> values{0.0, 1.0};
    std::vector<int> counts{2, 2};
};

/// The surface whose curve at u has the poles `curve(u)`. A closed one asks for some curves before 0
/// and after 1, so that it closes smoothly. Null when it can't be made exactly enough.
occ::handle<Geom_BSplineSurface> Skin(const std::function<std::optional<Poles>(double)>& curve, bool closed, const AcrossKnots& across) {
    constexpr int kExtra = 8;
    for (int spans = 8; spans <= kMostSpans; spans *= 2) {
        const int extra = closed ? kExtra : 0;
        const int rows = spans + 1 + 2 * extra;
        std::vector<Poles> poles;
        std::vector<double> places;
        for (int i = -extra; i <= spans + extra; ++i) {
            places.push_back(static_cast<double>(i) / spans);
            auto row = curve(places.back());
            if (!row) {
                return {};
            }
            poles.push_back(std::move(*row));
        }
        const int width = static_cast<int>(poles.front().size());
        NCollection_Array1<double> flat(1, rows + kSkinDegree + 1);
        NCollection_Array1<double> at(1, rows);
        NCollection_Array1<int> orders(1, rows);
        orders.Init(0);
        NCollection_Array1<double> values(1, rows * width * 3);
        for (int i = 0; i < rows; ++i) {
            at(i + 1) = places[static_cast<std::size_t>(i)];
            for (int k = 0; k < width; ++k) {
                const gp_Pnt& p = poles[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)];
                for (int axis = 0; axis < 3; ++axis) {
                    values(3 * (i * width + k) + axis + 1) = p.Coord(axis + 1);
                }
            }
        }
        for (int i = 1; i <= kSkinDegree + 1; ++i) {
            flat(i) = places.front();
            flat(rows + i) = places.back();
        }
        std::vector<double> inner;
        for (int i = 1; i < rows - kSkinDegree; ++i) {
            double sum = 0.0;
            for (int j = 0; j < kSkinDegree; ++j) {
                sum += places[static_cast<std::size_t>(i + j)];
            }
            flat(kSkinDegree + 1 + i) = sum / kSkinDegree;
            inner.push_back(sum / kSkinDegree);
        }
        int problem = 0;
        BSplCLib::Interpolate(kSkinDegree, flat, at, orders, width * 3, values(1), problem);
        if (problem != 0) {
            return {};
        }
        NCollection_Array2<gp_Pnt> grid(1, rows, 1, width);
        for (int i = 0; i < rows; ++i) {
            for (int k = 0; k < width; ++k) {
                const int start = 3 * (i * width + k);
                grid(i + 1, k + 1) = gp_Pnt(values(start + 1), values(start + 2), values(start + 3));
            }
        }
        NCollection_Array1<double> uKnots(1, static_cast<int>(inner.size()) + 2);
        NCollection_Array1<int> uCounts(1, uKnots.Length());
        uCounts.Init(1);
        uKnots(1) = places.front();
        uKnots(uKnots.Upper()) = places.back();
        uCounts(1) = uCounts(uCounts.Upper()) = kSkinDegree + 1;
        for (std::size_t i = 0; i < inner.size(); ++i) {
            uKnots(static_cast<int>(i) + 2) = inner[i];
        }
        NCollection_Array1<double> vKnots(1, static_cast<int>(across.values.size()));
        NCollection_Array1<int> vCounts(1, vKnots.Length());
        for (std::size_t i = 0; i < across.values.size(); ++i) {
            vKnots(static_cast<int>(i) + 1) = across.values[i];
            vCounts(static_cast<int>(i) + 1) = across.counts[i];
        }
        occ::handle<Geom_BSplineSurface> surface =
            new Geom_BSplineSurface(grid, uKnots, vKnots, uCounts, vCounts, kSkinDegree, across.degree);
        double worst = 0.0;
        for (int i = 0; i < spans && worst <= kExact; ++i) {
            const double middle = (i + 0.5) / spans;
            const auto wanted = curve(middle);
            if (!wanted) {
                return {};
            }
            const occ::handle<Geom_BSplineCurve> made = occ::down_cast<Geom_BSplineCurve>(surface->UIso(middle));
            for (int k = 0; k < width; ++k) {
                worst = std::max(worst, made->Pole(k + 1).Distance((*wanted)[static_cast<std::size_t>(k)]));
            }
        }
        if (worst <= kExact) {
            if (closed) {
                surface->Segment(0.0, 1.0, across.values.front(), across.values.back());
            }
            return surface;
        }
    }
    return {};
}

/// The first poles of a curve of this degree over a span, from its derivatives where it starts.
Poles FirstPoles(const gp_Pnt& start, const std::vector<gp_Vec>& derivatives, int degree, double span) {
    // The differences between the poles: the k-th is (d - k)! / d! times the k-th derivative.
    std::vector<gp_Vec> steps;
    double factor = 1.0;
    for (std::size_t k = 0; k < derivatives.size(); ++k) {
        factor *= span / (degree - static_cast<int>(k));
        steps.push_back(derivatives[k] * factor);
    }
    Poles poles{start};
    for (std::size_t i = 1; i <= derivatives.size(); ++i) {
        gp_Vec offset;
        double choose = 1.0;
        for (std::size_t k = 1; k <= i; ++k) {
            choose = choose * static_cast<double>(i - k + 1) / static_cast<double>(k);
            offset += steps[k - 1] * choose;
        }
        poles.push_back(start.Translated(offset));
    }
    return poles;
}

// --- Edges that follow on each other ---

struct Link {
    FaceBorder border;
    std::vector<FaceBorder> all; // Of both faces
    double length = 0.0;
    bool turned = false;         // Runs against the parameter of the edge

    [[nodiscard]] double ParameterAt(double part) const {
        const BRepAdaptor_Curve curve(border.edge);
        const double from = turned ? 1.0 - part : part;
        if (from <= 0.0 || from >= 1.0) {
            return from <= 0.0 ? border.first : border.last;
        }
        return GCPnts_AbscissaPoint(curve, from * length, border.first, border.first + from * (border.last - border.first), 1.0e-9).Parameter();
    }
    [[nodiscard]] gp_Pnt PointAt(double part) const { return BRepAdaptor_Curve(border.edge).Value(ParameterAt(part)); }
    [[nodiscard]] gp_Vec RunAt(double part) const {
        gp_Pnt at;
        gp_Vec run;
        BRepAdaptor_Curve(border.edge).D1(ParameterAt(part), at, run);
        return turned ? run.Reversed() : run;
    }
};

struct Chain {
    std::vector<Link> links;
    std::vector<double> ends; // Where each link ends, from 0 to 1
    bool closed = false;
    double shift = 0.0;       // Where the chain starts. Only for a single edge that closes smoothly

    [[nodiscard]] bool IsRound() const {
        return closed && links.size() == 1 && links.front().RunAt(0.0).Angle(links.front().RunAt(1.0)) < kStraight;
    }
    void SpreadByLength() {
        double total = 0.0;
        for (const auto& link : links) {
            total += link.length;
        }
        double sum = 0.0;
        ends.clear();
        for (const auto& link : links) {
            sum += link.length;
            ends.push_back(sum / total);
        }
        ends.back() = 1.0;
    }
    void Turn() {
        std::reverse(links.begin(), links.end());
        for (auto& link : links) {
            link.turned = !link.turned;
        }
        SpreadByLength();
    }
    struct Place {
        const Link* link = nullptr;
        double part = 0.0;
    };
    /// `near` lies in the link that is meant, for a place where two of them meet.
    [[nodiscard]] Place At(double place, double near) const {
        if (IsRound()) {
            const double at = place + shift;
            return {&links.front(), at - std::floor(at)};
        }
        std::size_t i = 0;
        while (i + 1 < links.size() && ends[i] < near) {
            ++i;
        }
        const double start = i == 0 ? 0.0 : ends[i - 1];
        return {&links[i], std::clamp((place - start) / (ends[i] - start), 0.0, 1.0)};
    }
    [[nodiscard]] gp_Pnt PointAt(double place) const {
        const Place at = At(place, place);
        return at.link->PointAt(at.part);
    }
};

Result<Chain> ChainOf(const BlendRim& rim) {
    using Outcome = Result<Chain>;
    const TopoDS_Shape body = rim.body ? UnwrapShape(rim.body) : TopoDS_Shape();
    const ShapeMap all = SubShapes(body, TopAbs_EDGE);
    std::vector<Link> open;
    for (const int index : rim.edges) {
        if (index < 0 || index >= all.Extent()) {
            return Outcome::Failure("An edge is missing");
        }
        Link link;
        link.all = BordersOf(body, TopoDS::Edge(all(index + 1)));
        if (link.all.empty()) {
            return Outcome::Failure("Select edges of a face");
        }
        link.border = link.all.front();
        link.length = GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(link.border.edge));
        open.push_back(std::move(link));
    }
    if (open.empty()) {
        return Outcome::Failure("Select at least one edge on each side");
    }
    Chain chain;
    chain.links.push_back(open.front());
    open.erase(open.begin());
    const auto meets = [](const gp_Pnt& a, const gp_Pnt& b) { return a.Distance(b) < 10.0 * kSewing; };
    while (!open.empty()) {
        const gp_Pnt start = chain.links.front().PointAt(0.0);
        const gp_Pnt end = chain.links.back().PointAt(1.0);
        bool found = false;
        for (auto it = open.begin(); it != open.end() && !found; ++it) {
            for (const bool turned : {false, true}) {
                it->turned = turned;
                if (meets(it->PointAt(0.0), end)) {
                    chain.links.push_back(*it);
                    found = true;
                } else if (meets(it->PointAt(1.0), start)) {
                    chain.links.insert(chain.links.begin(), *it);
                    found = true;
                }
                if (found) {
                    break;
                }
            }
            if (found) {
                open.erase(it);
                break;
            }
        }
        if (!found) {
            return Outcome::Failure("The edges of one side must follow on each other");
        }
    }
    chain.closed = meets(chain.links.front().PointAt(0.0), chain.links.back().PointAt(1.0));
    // The faces of one side should follow on each other as well.
    for (std::size_t i = 0; i < chain.links.size(); ++i) {
        auto& link = chain.links[i];
        if (rim.otherFace && link.all.size() < 2) {
            return Outcome::Failure("There is no second face beside this edge");
        }
        std::size_t choice = rim.otherFace ? 1 : 0;
        if (i > 0 && link.all.size() > 1) {
            const auto before = chain.links[i - 1].border.At(chain.links[i - 1].ParameterAt(1.0));
            double best = std::numeric_limits<double>::max();
            for (std::size_t k = 0; k < link.all.size() && before; ++k) {
                const auto here = link.all[k].At(link.ParameterAt(0.0));
                const double angle = here ? here->ahead.Angle(before->ahead) : best;
                if (angle < best) {
                    best = angle;
                    choice = k;
                }
            }
        }
        link.border = link.all[choice];
    }
    chain.SpreadByLength();
    return Outcome::Success(std::move(chain));
}

/// Whether two links that follow on each other have a corner between them, or their faces do.
bool HasCorner(const Chain& chain) {
    const std::size_t count = chain.links.size();
    for (std::size_t i = 0; i < count; ++i) {
        if (i + 1 == count && !chain.closed) {
            break;
        }
        const Link& one = chain.links[i];
        const Link& next = chain.links[(i + 1) % count];
        const auto a = one.border.At(one.ParameterAt(1.0));
        const auto b = next.border.At(next.ParameterAt(0.0));
        if (!a || !b || a->ahead.Angle(b->ahead) > 10.0 * kStraight || one.RunAt(1.0).Angle(next.RunAt(0.0)) > 10.0 * kStraight) {
            return true;
        }
    }
    return false;
}

/// How far the two chains are from each other when they run side by side.
double Spread(const Chain& a, const Chain& b) {
    constexpr int kSteps = 24;
    double sum = 0.0;
    for (int i = 0; i <= kSteps; ++i) {
        const double at = static_cast<double>(i) / kSteps;
        sum += a.PointAt(at).SquareDistance(b.PointAt(at));
    }
    return sum;
}

/// Turns and shifts `b` so that it runs along `a`, and lets corners meet corners when both have as many.
void Align(Chain& a, Chain& b) {
    const bool inPairs = a.links.size() == b.links.size() && a.closed == b.closed;
    std::vector<Chain> tries;
    for (const bool turned : {false, true}) {
        Chain one = b;
        if (turned) {
            one.Turn();
        }
        if (one.IsRound()) {
            const gp_Pnt start = a.PointAt(0.0);
            double nearest = std::numeric_limits<double>::max();
            const auto look = [&](double from, double to) {
                constexpr int kSteps = 48;
                double best = one.shift;
                for (int i = 0; i <= kSteps; ++i) {
                    Chain moved = one;
                    moved.shift = from + (to - from) * i / kSteps;
                    const double distance = moved.PointAt(0.0).Distance(start);
                    if (distance < nearest - 1.0e-9) {
                        nearest = distance;
                        best = moved.shift;
                    }
                }
                one.shift = best;
            };
            look(0.0, 1.0);
            for (double width = 1.0 / 48.0; width > 1.0e-6; width /= 20.0) {
                look(one.shift - width, one.shift + width);
            }
            tries.push_back(one);
        } else if (one.closed && a.closed) {
            for (std::size_t i = 0; i < one.links.size(); ++i) {
                std::rotate(one.links.begin(), one.links.begin() + 1, one.links.end());
                one.SpreadByLength();
                if (inPairs) {
                    one.ends = a.ends;
                }
                tries.push_back(one);
            }
        } else {
            if (inPairs) {
                one.ends = a.ends;
            }
            tries.push_back(one);
        }
    }
    b = *std::min_element(tries.begin(), tries.end(), [&](const Chain& x, const Chain& y) { return Spread(a, x) < Spread(a, y); });
}

/// The poles at one end of the curve across the blend, from the edge on.
std::optional<Poles> EndPoles(const Chain::Place& place, const BlendRim& rim, int degree, double distance) {
    const auto point = place.link->border.At(place.link->ParameterAt(place.part));
    if (!point) {
        return std::nullopt;
    }
    std::vector<gp_Vec> derivatives;
    if (rim.smoothness != Smoothness::Touching) {
        const auto all = point->spot.Follow(gp_Vec(point->ahead) * (rim.tension * distance), {}, {});
        derivatives.assign(all.begin(), all.begin() + static_cast<int>(rim.smoothness));
    }
    return FirstPoles(point->spot.at, derivatives, degree, 1.0);
}

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return properties.Mass();
}

Out Sewn(const std::vector<TopoDS_Shape>& faces, const char* failure) {
    TopoDS_Shape made = faces.front();
    if (faces.size() > 1) {
        BRepBuilderAPI_Sewing sewing(kSewing);
        for (const auto& face : faces) {
            sewing.Add(face);
        }
        sewing.Perform();
        made = sewing.SewedShape();
    }
    if (made.IsNull() || AreaOf(made) < 1.0e-6 || !BRepCheck_Analyzer(made, true).IsValid()) {
        return Out::Failure(failure);
    }
    return Out::Success(WrapShape(made));
}

/// Sewn along the side where a closed surface meets itself.
TopoDS_Shape FaceFrom(const occ::handle<Geom_BSplineSurface>& surface) {
    BRepBuilderAPI_MakeFace face(surface, Precision::Confusion());
    return face.IsDone() ? TopoDS_Shape(face.Face()) : TopoDS_Shape();
}

// --- Matching ---

/// A face with four sides whose border at v = 0 is the edge. u and v run from 0 to 1.
struct Patch {
    occ::handle<Geom_BSplineSurface> surface;
    bool closed = false;   // In u
    bool turned = false;   // The surface was mirrored, so its normal points the other way
};

bool IsPlain(const Geom_BSplineSurface& s) {
    if (s.IsURational() || s.IsVRational() || s.IsUPeriodic() || s.IsVPeriodic()) {
        return false;
    }
    return s.Continuity() != GeomAbs_C0 && s.Continuity() != GeomAbs_G1;
}

Result<Patch> PatchAt(const FaceBorder& border) {
    using Outcome = Result<Patch>;
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(border.face, u0, u1, v0, v1);
    const double nearU = 1.0e-4 * (u1 - u0);
    const double nearV = 1.0e-4 * (v1 - v0);
    int side = -1; // 0 and 1: u is constant, 2 and 3: v is
    for (TopExp_Explorer it(border.face, TopAbs_EDGE); it.More(); it.Next()) {
        double first = 0.0;
        double last = 0.0;
        const auto trace = BRep_Tool::CurveOnSurface(TopoDS::Edge(it.Current()), border.face, first, last);
        std::array<bool, 4> on{true, true, true, true};
        for (int i = 0; i <= 16 && !trace.IsNull(); ++i) {
            const gp_Pnt2d at = trace->Value(first + (last - first) * i / 16);
            on[0] = on[0] && std::abs(at.X() - u0) < nearU;
            on[1] = on[1] && std::abs(at.X() - u1) < nearU;
            on[2] = on[2] && std::abs(at.Y() - v0) < nearV;
            on[3] = on[3] && std::abs(at.Y() - v1) < nearV;
        }
        const auto found = std::find(on.begin(), on.end(), true);
        if (trace.IsNull() || found == on.end()) {
            return Outcome::Failure("The face is trimmed. Only a face with four sides, or a tube, can be matched");
        }
        if (it.Current().IsSame(border.edge)) {
            side = static_cast<int>(found - on.begin());
            const double from = side < 2 ? std::abs(trace->Value(first).Y() - trace->Value(last).Y()) / (v1 - v0)
                                         : std::abs(trace->Value(first).X() - trace->Value(last).X()) / (u1 - u0);
            if (from < 1.0 - 1.0e-3) {
                return Outcome::Failure("The side of the face has several edges. Select one with a single edge");
            }
        }
    }
    if (side < 0) {
        return Outcome::Failure("An edge is missing");
    }
    occ::handle<Geom_Surface> base = new Geom_RectangularTrimmedSurface(border.surface, u0, u1, v0, v1);
    occ::handle<Geom_BSplineSurface> made = GeomConvert::SurfaceToBSplineSurface(base);
    if (made.IsNull()) {
        return Outcome::Failure("The face could not be converted");
    }
    if (!IsPlain(*made)) {
        const GeomConvert_ApproxSurface near(base, 0.5 * kExact, GeomAbs_C2, GeomAbs_C2, 9, 9, 64, 1);
        if (!near.HasResult() || near.MaxError() > kSewing) {
            return Outcome::Failure("The face is too uneven to be matched");
        }
        made = near.Surface();
    }
    Patch patch;
    if (side < 2) {
        made->ExchangeUV();
        patch.turned = !patch.turned;
    }
    if (side == 1 || side == 3) {
        made->VReverse();
        patch.turned = !patch.turned;
    }
    NCollection_Array1<double> knots(made->UKnots());
    BSplCLib::Reparametrize(0.0, 1.0, knots);
    made->SetUKnots(knots);
    NCollection_Array1<double> across(made->VKnots());
    BSplCLib::Reparametrize(0.0, 1.0, across);
    made->SetVKnots(across);
    patch.closed = made->Value(0.0, 0.0).Distance(made->Value(1.0, 0.0)) < kSewing &&
                   made->Value(0.0, 0.5).Distance(made->Value(1.0, 0.5)) < kSewing;
    patch.surface = made;
    return Outcome::Success(patch);
}

/// What each of the first poles of a curve over [0, reach] adds to the poles of the whole surface.
/// The surface has all knots that this needs.
std::vector<std::vector<double>> Shares(const Geom_BSplineSurface& surface, int count, double reach) {
    const int degree = surface.VDegree();
    std::vector<std::vector<double>> shares;
    const bool whole = reach >= 1.0;
    for (int i = 0; i < count; ++i) {
        const int poleCount = whole ? degree + 1 : degree + 1 + count;
        NCollection_Array1<gp_Pnt> poles(1, poleCount);
        poles.Init(gp_Pnt());
        poles(i + 1) = gp_Pnt(1.0, 0.0, 0.0);
        NCollection_Array1<double> knots(1, whole ? 2 : 3);
        NCollection_Array1<int> counts(1, knots.Length());
        counts.Init(degree + 1);
        knots(1) = 0.0;
        knots(knots.Upper()) = 1.0;
        if (!whole) {
            knots(2) = reach;
            counts(2) = count;
        }
        occ::handle<Geom_BSplineCurve> curve = new Geom_BSplineCurve(poles, knots, counts, degree);
        for (int k = 2; k < surface.NbVKnots(); ++k) {
            curve->InsertKnot(surface.VKnot(k), surface.VMultiplicity(k), 1.0e-12, false);
        }
        std::vector<double> share;
        for (int k = 1; k <= curve->NbPoles(); ++k) {
            share.push_back(curve->Pole(k).X());
        }
        shares.push_back(std::move(share));
    }
    return shares;
}

} // namespace

Out BlendEdges(const BlendRim& from, const BlendRim& to) {
    constexpr const char* kFailure = "The blend would cross itself. Try another tension or less smoothness";
    return Guarded(kFailure, [&]() -> Out {
        for (const auto* rim : {&from, &to}) {
            if (rim->tension < 0.05 || rim->tension > 5.0) {
                return Out::Failure("The tension must be between 0.05 and 5");
            }
        }
        auto a = ChainOf(from);
        auto b = ChainOf(to);
        if (!a || !b) {
            return Out::Failure(a ? b.error : a.error);
        }
        if (a.value.closed != b.value.closed) {
            return Out::Failure("Both sides must be open, or both closed");
        }
        for (const auto& [chain, rim] : {std::pair{&a.value, &from}, std::pair{&b.value, &to}}) {
            if (rim->smoothness != Smoothness::Touching && !chain->IsRound() && HasCorner(*chain)) {
                return Out::Failure("The edges have a corner. The blend can only touch them there");
            }
        }
        // A round edge can start anywhere, so it is the one that follows.
        if (a.value.IsRound() && !b.value.IsRound()) {
            Align(b.value, a.value);
        } else {
            Align(a.value, b.value);
        }
        const bool closed = a.value.IsRound() && b.value.IsRound();
        std::vector<double> cuts{0.0, 1.0};
        for (const auto* chain : {&a.value, &b.value}) {
            if (!chain->IsRound()) {
                cuts.insert(cuts.end(), chain->ends.begin(), chain->ends.end());
            }
        }
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double x, double y) { return y - x < 1.0e-6; }), cuts.end());
        cuts.back() = 1.0;

        AcrossKnots across;
        across.degree = static_cast<int>(from.smoothness) + static_cast<int>(to.smoothness) + 1;
        across.counts = {across.degree + 1, across.degree + 1};
        std::vector<TopoDS_Shape> faces;
        for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
            const double start = cuts[i];
            const double width = cuts[i + 1] - start;
            const double middle = start + 0.5 * width;
            const auto surface = Skin(
                [&](double u) -> std::optional<Poles> {
                    const auto one = a.value.At(start + u * width, middle);
                    const auto two = b.value.At(start + u * width, middle);
                    const double distance = one.link->PointAt(one.part).Distance(two.link->PointAt(two.part));
                    auto poles = EndPoles(one, from, across.degree, distance);
                    const auto rest = EndPoles(two, to, across.degree, distance);
                    if (!poles || !rest) {
                        return std::nullopt;
                    }
                    poles->insert(poles->end(), rest->rbegin(), rest->rend());
                    return poles;
                },
                closed, across);
            if (surface.IsNull()) {
                return Out::Failure("The edges are too uneven for a blend");
            }
            const TopoDS_Shape face = FaceFrom(surface);
            if (face.IsNull()) {
                return Out::Failure(kFailure);
            }
            faces.push_back(face);
        }
        return Sewn(faces, kFailure);
    });
}

Out MatchEdge(const Shape& surface, int edge, const Shape& other, int otherEdge, const MatchSpec& spec) {
    constexpr const char* kFailure = "The surface would cross itself. Try less smoothness or a longer reach";
    return Guarded(kFailure, [&]() -> Out {
        if (spec.reach < 0.05 || spec.reach > 1.0) {
            return Out::Failure("The part that changes must be between 5 and 100 percent");
        }
        const TopoDS_Shape body = surface ? UnwrapShape(surface) : TopoDS_Shape();
        const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
        if (edge < 0 || edge >= edges.Extent()) {
            return Out::Failure("An edge is missing");
        }
        const auto own = BordersOf(body, TopoDS::Edge(edges(edge + 1)));
        if (own.size() != 1) {
            return Out::Failure("Select an open edge of a surface");
        }
        for (TopExp_Explorer it(own.front().face, TopAbs_VERTEX); it.More(); it.Next()) {
            bool onEdge = false;
            for (TopExp_Explorer end(own.front().edge, TopAbs_VERTEX); end.More(); end.Next()) {
                onEdge = onEdge || end.Current().IsSame(it.Current());
            }
            if (!onEdge) {
                continue;
            }
            for (TopExp_Explorer side(own.front().face, TopAbs_EDGE); side.More(); side.Next()) {
                for (TopExp_Explorer end(side.Current(), TopAbs_VERTEX); end.More(); end.Next()) {
                    if (end.Current().IsSame(it.Current()) && BordersOf(body, TopoDS::Edge(side.Current())).size() > 1) {
                        return Out::Failure("Other faces are joined to the sides of this one, and would come apart");
                    }
                }
            }
        }
        auto patch = PatchAt(own.front());
        if (!patch) {
            return Out::Failure(patch.error);
        }
        BlendRim rim{other, {otherEdge}, spec.smoothness, 1.0, spec.otherFace};
        auto target = ChainOf(rim);
        if (!target) {
            return Out::Failure(target.error);
        }
        if (target.value.links.front().border.face.IsSame(own.front().face)) {
            return Out::Failure("Select an edge of another surface");
        }
        const Geom_BSplineSurface& before = *patch.value.surface;
        const bool closed = patch.value.closed;
        if (!spec.nearest && closed != target.value.closed) {
            return Out::Failure("One edge is closed and the other one is open. Use the nearest points instead");
        }
        // The places along the own edge, by length.
        const occ::handle<Geom_Curve> border = before.VIso(0.0);
        const GeomAdaptor_Curve borderCurve(border);
        const double borderLength = GCPnts_AbscissaPoint::Length(borderCurve);
        const auto partAt = [&](double u) { return GCPnts_AbscissaPoint::Length(borderCurve, 0.0, u) / borderLength; };
        const auto spread = [&](const Chain& chain) {
            double sum = 0.0;
            for (int i = 0; i <= 24; ++i) {
                const double u = i / 24.0;
                sum += chain.PointAt(partAt(u)).SquareDistance(border->Value(u));
            }
            return sum;
        };
        Chain& goal = target.value;
        if (!spec.nearest) {
            Chain best = goal;
            for (const bool turned : {false, true}) {
                Chain one = goal;
                if (turned) {
                    one.Turn();
                }
                double step = one.IsRound() ? 1.0 / 48.0 : 0.0;
                for (int i = 0; i < 48 && step > 0.0; ++i) {
                    Chain moved = one;
                    moved.shift = i * step;
                    if (spread(moved) < spread(best)) {
                        best = moved;
                    }
                }
                if (spread(one) < spread(best)) {
                    best = one;
                }
            }
            for (double step = 1.0 / 96.0; best.IsRound() && step > 1.0e-7; step *= 0.5) {
                for (const double way : {-step, step}) {
                    Chain moved = best;
                    moved.shift += way;
                    if (spread(moved) < spread(best)) {
                        best = moved;
                    }
                }
            }
            goal = best;
        }
        const Link& link = goal.links.front();
        double first = 0.0;
        double last = 0.0;
        const occ::handle<Geom_Curve> line = BRep_Tool::Curve(link.border.edge, first, last);
        std::string problem;
        const auto placeOn = [&](double u) -> std::optional<double> {
            if (!spec.nearest) {
                const double part = closed ? partAt(u - std::floor(u)) : partAt(u);
                return link.ParameterAt(goal.At(part, part).part);
            }
            const gp_Pnt at = border->Value(closed ? u - std::floor(u) : u);
            const GeomAPI_ProjectPointOnCurve near(at, line, first, last);
            double best = std::numeric_limits<double>::max();
            double place = first;
            if (near.NbPoints() > 0) {
                best = near.LowerDistance();
                place = near.LowerDistanceParameter();
            }
            for (const double end : {first, last}) {
                const double distance = line->Value(end).Distance(at);
                if (distance < best - 1.0e-7) {
                    gp_Pnt there;
                    gp_Vec run;
                    line->D1(end, there, run);
                    const gp_Vec way(there, at);
                    if (way.Magnitude() > kSewing && std::abs(way.Dot(run)) > 1.0e-3 * way.Magnitude() * run.Magnitude()) {
                        problem = "The other edge is too short for the nearest points. Use the whole edge instead";
                        return std::nullopt;
                    }
                    best = distance;
                    place = end;
                }
            }
            return place;
        };

        // The surface as it is, with enough poles to be bent.
        const int count = static_cast<int>(spec.smoothness) + 1;
        occ::handle<Geom_BSplineSurface> fine = occ::down_cast<Geom_BSplineSurface>(before.Copy());
        fine->IncreaseDegree(fine->UDegree(), std::max(fine->VDegree(), 2 * count - 1));
        if (spec.reach < 1.0) {
            fine->InsertVKnot(spec.reach, count, 1.0e-9, false);
        }
        const double reach = spec.reach < 1.0 ? spec.reach : 1.0;
        const auto shares = Shares(*fine, count, reach);
        if (static_cast<int>(shares.front().size()) != fine->NbVPoles()) {
            return Out::Failure(kFailure);
        }
        const auto curveAt = [&](double u) -> std::optional<Poles> {
            const double at = closed ? u - std::floor(u) : u;
            const occ::handle<Geom_BSplineCurve> across = occ::down_cast<Geom_BSplineCurve>(fine->UIso(at));
            Poles poles;
            for (int k = 1; k <= across->NbPoles(); ++k) {
                poles.push_back(across->Pole(k));
            }
            const auto parameter = placeOn(u);
            const auto point = parameter ? link.border.At(*parameter) : std::nullopt;
            if (!point) {
                return std::nullopt;
            }
            gp_Pnt start;
            std::array<gp_Vec, 3> have;
            across->D3(0.0, start, have[0], have[1], have[2]);
            std::vector<gp_Vec> change;
            if (spec.smoothness != Smoothness::Touching) {
                // Keeps its speed and its slant along the edge.
                const double slant = have[0].Dot(gp_Vec(point->along));
                const double rest = std::sqrt(std::max(0.0, have[0].SquareMagnitude() - slant * slant));
                const gp_Vec way = gp_Vec(point->along) * slant + gp_Vec(point->ahead) * rest;
                const auto want = point->spot.Follow(way, have[1], have[2]);
                for (int k = 0; k + 1 < count; ++k) {
                    change.push_back(want[static_cast<std::size_t>(k)] - have[static_cast<std::size_t>(k)]);
                }
            }
            const gp_Vec move(start, point->spot.at);
            const auto offsets = FirstPoles(gp_Pnt().Translated(move), change, fine->VDegree(), reach);
            for (std::size_t i = 0; i < offsets.size(); ++i) {
                for (std::size_t k = 0; k < poles.size(); ++k) {
                    poles[k].Translate(gp_Vec(gp_Pnt(), offsets[i]) * shares[i][k]);
                }
            }
            return poles;
        };
        AcrossKnots across;
        across.degree = fine->VDegree();
        across.values.clear();
        across.counts.clear();
        for (int k = 1; k <= fine->NbVKnots(); ++k) {
            across.values.push_back(fine->VKnot(k));
            across.counts.push_back(fine->VMultiplicity(k));
        }
        const auto made = Skin(curveAt, closed, across);
        if (made.IsNull()) {
            return Out::Failure(problem.empty() ? "The edges are too uneven to be matched" : problem);
        }
        TopoDS_Shape face = FaceFrom(made);
        if (face.IsNull()) {
            return Out::Failure(kFailure);
        }
        if (patch.value.turned != (own.front().face.Orientation() == TopAbs_REVERSED)) {
            face.Reverse();
        }
        std::vector<TopoDS_Shape> parts{face};
        const ShapeMap faces = SubShapes(body, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            if (!faces(i).IsSame(own.front().face)) {
                parts.push_back(faces(i));
            }
        }
        return Sewn(parts, kFailure);
    });
}

} // namespace spark3d::kernel
