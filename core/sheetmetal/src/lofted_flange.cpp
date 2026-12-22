#include "convert_solid.hpp"
#include "section_chain.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

using kernel::ProfileCurve;

constexpr double kFullTurn = 2.0 * std::numbers::pi;

double PositiveAngle(double angle) {
    const double turns = std::fmod(angle, kFullTurn);
    return turns < 0.0 ? turns + kFullTurn : turns;
}

/// A closed section that bulges outwards everywhere, seen as its tangents. The flat pieces of the
/// sheet touch both sections along parallel tangents, so every one of them is exactly flat.
class RoundSection {
public:
    /// `pieces` run counterclockwise. Sharp corners get the radius `corner`.
    static kernel::Result<RoundSection> From(const std::vector<Piece>& pieces, double corner) {
        using Out = kernel::Result<RoundSection>;
        const std::string notRound = "Both sections must bulge outwards everywhere, like a circle or a rectangle";
        RoundSection section;
        double total = 0.0;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const Piece& piece = pieces[i];
            const Piece& next = pieces[(i + 1) % pieces.size()];
            const gp_Vec2d run = piece.Direction(false);
            const double start = PositiveAngle(std::atan2(-run.X(), run.Y())); // Of the outward normal
            if (piece.IsLine()) {
                section.directions_.push_back(start);
            } else {
                section.arcs_.push_back({start, piece.turn, piece.center, piece.Radius()});
            }
            const double turn = piece.turn > kFullTurn - kAngleTolerance ? 0.0 : piece.Direction(true).Angle(next.Direction(false));
            total += piece.turn + turn;
            if (piece.turn < 0.0 || turn < -1.0e-6 || turn > std::numbers::pi - kAngleTolerance) {
                return Out::Failure(notRound);
            }
            if (turn < 1.0e-6) {
                continue;
            }
            // The center lies one radius inside of both neighbors.
            const gp_Vec2d in = piece.Direction(true);
            const gp_Vec2d middle = in.Rotated(0.5 * turn);
            const gp_Vec2d inwards(-middle.Y(), middle.X());
            section.arcs_.push_back({PositiveAngle(std::atan2(-in.X(), in.Y())), turn,
                                     piece.to.Translated(inwards * (corner / std::cos(0.5 * turn))), corner});
        }
        return std::abs(total - kFullTurn) < 1.0e-3 ? Out::Success(std::move(section)) : Out::Failure(notRound);
    }

    /// The normals of the straight sides.
    [[nodiscard]] const std::vector<double>& Directions() const { return directions_; }

    /// How far the section reaches in a direction.
    [[nodiscard]] double Reach(double direction) const {
        const gp_Vec2d n(std::cos(direction), std::sin(direction));
        const Arc* best = nullptr;
        double off = HUGE_VAL;
        for (const auto& arc : arcs_) {
            const double at = PositiveAngle(direction - arc.start);
            const double outside = at <= arc.turn ? 0.0 : std::min(at - arc.turn, kFullTurn - at);
            if (outside < off) {
                off = outside;
                best = &arc;
            }
        }
        return best->center.X() * n.X() + best->center.Y() * n.Y() + best->radius;
    }

private:
    struct Arc {
        double start = 0.0; // Direction of the outward normal where it begins
        double turn = 0.0;
        gp_Pnt2d center;
        double radius = 0.0;
    };
    std::vector<Arc> arcs_;
    std::vector<double> directions_;
};

/// The directions of the flat pieces: those of all straight sides, and more where the sections are round.
std::vector<double> FacetDirections(const RoundSection& a, const RoundSection& b, int facets) {
    std::vector<double> sides = a.Directions();
    sides.insert(sides.end(), b.Directions().begin(), b.Directions().end());
    std::sort(sides.begin(), sides.end());
    sides.erase(std::unique(sides.begin(), sides.end(), [](double x, double y) { return y - x < 1.0e-6; }), sides.end());
    if (sides.size() > 1 && sides.front() + kFullTurn - sides.back() < 1.0e-6) {
        sides.pop_back();
    }
    if (sides.empty()) {
        sides.push_back(0.0);
    }
    std::vector<double> all;
    const double step = 0.5 * std::numbers::pi / facets;
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const double end = i + 1 < sides.size() ? sides[i + 1] : sides.front() + kFullTurn;
        const int parts = std::max(1, static_cast<int>(std::ceil((end - sides[i]) / step - 1.0e-6)));
        for (int part = 0; part < parts; ++part) {
            all.push_back(sides[i] + (end - sides[i]) * part / parts);
        }
    }
    return all;
}

/// Where the tangents in neighboring directions meet: the corners of a polygon around the section.
/// Corner i lies between the directions i and i + 1. Nothing when a side of it would have no length.
std::optional<std::vector<gp_Pnt2d>> Corners(const RoundSection& section, const std::vector<double>& directions) {
    std::vector<gp_Pnt2d> corners;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const double a = directions[i];
        const double b = directions[(i + 1) % directions.size()];
        const double ra = section.Reach(a);
        const double rb = section.Reach(b);
        const double det = std::sin(b - a);
        if (std::abs(det) < 1.0e-9) {
            return std::nullopt;
        }
        corners.emplace_back((ra * std::sin(b) - rb * std::sin(a)) / det, (rb * std::cos(a) - ra * std::cos(b)) / det);
    }
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const gp_Vec2d side(corners[(i + directions.size() - 1) % directions.size()], corners[i]);
        if (side.Dot(gp_Vec2d(-std::sin(directions[i]), std::cos(directions[i]))) < kLengthTolerance) {
            return std::nullopt;
        }
    }
    return corners;
}

struct Facets {
    std::vector<gp_Pnt> low; // Both run the same way around
    std::vector<gp_Pnt> high;
};

/// The solid between the two polygons. Null when it could not be closed.
TopoDS_Shape SolidBetween(const Facets& facets) {
    BRepBuilderAPI_Sewing sewing(1.0e-5);
    BRepBuilderAPI_MakePolygon bottom;
    BRepBuilderAPI_MakePolygon top;
    const std::size_t count = facets.low.size();
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t next = (i + 1) % count;
        bottom.Add(facets.low[i]);
        top.Add(facets.high[i]);
        BRepBuilderAPI_MakePolygon side(facets.low[i], facets.low[next], facets.high[next], facets.high[i], true);
        BRepBuilderAPI_MakeFace face(side.Wire(), true);
        if (!face.IsDone()) {
            return {};
        }
        sewing.Add(face.Shape());
    }
    bottom.Close();
    top.Close();
    sewing.Add(BRepBuilderAPI_MakeFace(bottom.Wire(), true).Face());
    sewing.Add(BRepBuilderAPI_MakeFace(top.Wire(), true).Face());
    sewing.Perform();
    const ShapeMap shells = SubShapes(sewing.SewedShape(), TopAbs_SHELL);
    if (shells.Extent() != 1 || !BRep_Tool::IsClosed(shells(1))) {
        return {};
    }
    TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells(1))).Solid();
    BRepLib::OrientClosedSolid(solid);
    return solid;
}

/// The slot that opens the sheet, in the middle of the facet between the corners `i` and `i + 1`.
TopoDS_Shape Seam(const Facets& facets, std::size_t i, const LoftFlangeSpec& spec) {
    const std::size_t next = (i + 1) % facets.low.size();
    const gp_Vec low(facets.low[i], facets.low[next]);
    const gp_Vec high(facets.high[i], facets.high[next]);
    const gp_Pnt from = facets.low[i].Translated(low * 0.5);
    const gp_Pnt to = facets.high[i].Translated(high * 0.5);
    const gp_Vec up = gp_Vec(from, to).Normalized();
    const gp_Vec normal = low.Normalized().Crossed(up).Normalized();
    const gp_Vec across = up.Crossed(normal) * (0.5 * spec.gapMm);
    const double deep = 1.5 * spec.thicknessMm;
    const gp_Pnt base = from.Translated(normal * -deep);
    const gp_Vec length(from, to);
    BRepBuilderAPI_MakePolygon ring(base.Translated(across - length), base.Translated(-across - length),
                                    base.Translated(-across + length * 2.0), base.Translated(across + length * 2.0), true);
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(), normal * (2.0 * deep)).Shape();
}

/// Both sections, seen in the plane of the first one.
struct Sections {
    std::vector<Piece> first;
    std::vector<Piece> second;
    gp_Pnt origin;
    gp_Vec x;
    gp_Vec y;
    gp_Vec up; // To the second section, as long as the distance between them
};

kernel::Result<TopoDS_Shape> Build(const Sections& sections, const LoftFlangeSpec& spec, double corner) {
    using Out = kernel::Result<TopoDS_Shape>;
    const auto first = RoundSection::From(sections.first, corner);
    const auto second = RoundSection::From(sections.second, corner);
    if (!first || !second) {
        return Out::Failure(first ? second.error : first.error);
    }
    const auto directions = FacetDirections(first.value, second.value, spec.facets);
    const auto low = Corners(first.value, directions);
    const auto high = Corners(second.value, directions);
    if (!low || !high) {
        return Out::Failure("A side of a section is too short for its bends. Use fewer flat pieces or a smaller radius");
    }
    // The sheet is made longer first, so that its ends can be cut level with the sketches.
    const double height = sections.up.Magnitude();
    double lean = 0.0;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        lean = std::max(lean, (*low)[i].Distance((*high)[i]) / height);
    }
    const double skin = spec.radiusMm + spec.thicknessMm;
    // Square ends of plates and bends reach this much less far on one of their sides.
    const double setback = skin * std::tan(0.25 * std::numbers::pi / spec.facets);
    const double tilt = lean / std::hypot(1.0, lean);
    const double longer = (1.1 * (setback + spec.thicknessMm) * tilt + 0.1 * spec.thicknessMm) / height;
    Facets facets;
    Facets exact;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const auto place = [&](const gp_Pnt2d& p, double part) {
            return sections.origin.Translated(sections.x * p.X() + sections.y * p.Y() + sections.up * part);
        };
        const gp_Pnt a = place((*low)[i], 0.0);
        const gp_Pnt b = place((*high)[i], 1.0);
        exact.low.push_back(a);
        exact.high.push_back(b);
        facets.low.push_back(a.Translated(gp_Vec(a, b) * -longer));
        facets.high.push_back(b.Translated(gp_Vec(a, b) * longer));
    }
    const TopoDS_Shape solid = SolidBetween(facets);
    if (solid.IsNull()) {
        return Out::Failure("The flat pieces between the sections could not be made");
    }

    ConvertSpec cover;
    cover.thicknessMm = spec.thicknessMm;
    cover.radiusMm = spec.radiusMm;
    cover.outwards = spec.outwards;
    Layout layout;
    for (const auto& crease : FindCreases(solid)) {
        const auto isSide = [&](const Border& border) { return !border.normal.IsParallel(sections.up, 1.0e-6); };
        if (isSide(crease.sides[0]) && isSide(crease.sides[1])) {
            layout.faces.insert(crease.sides[0].face);
            layout.faces.insert(crease.sides[1].face);
            layout.bends.push_back(crease);
        }
    }
    if (layout.faces.size() != directions.size() || layout.bends.size() != directions.size()) {
        return Out::Failure("Two flat pieces lie in one plane. Use another number of flat pieces");
    }
    const auto ring = CoverSolid(solid, cover, std::move(layout));
    if (!ring) {
        return ring;
    }

    std::size_t widest = 0;
    double width = 0.0;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const std::size_t next = (i + 1) % directions.size();
        const double narrow = std::min(exact.low[i].Distance(exact.low[next]), exact.high[i].Distance(exact.high[next]));
        if (narrow > width + kLengthTolerance) {
            width = narrow;
            widest = i;
        }
    }
    const double size = 4.0 * ReachOf(solid);
    TopoDS_Shape sheet = CutAway(ring.value, HalfSpace(sections.origin, gp_Dir(-sections.up), size));
    sheet = CutAway(sheet, HalfSpace(sections.origin.Translated(sections.up), gp_Dir(sections.up), size));
    sheet = CutAway(sheet, Seam(exact, widest, spec));
    if (sheet.IsNull() || OnlySolid(sheet).IsNull()) {
        return Out::Failure("The seam does not fit on a flat piece. Use a smaller gap or fewer flat pieces");
    }
    return Out::Success(OnlySolid(sheet));
}

} // namespace

kernel::Result<kernel::Shape> SheetMetalEngine::MakeLoftedFlange(
    const std::vector<ProfileCurve>& first, const kernel::Plane3& firstPlane, const std::vector<ProfileCurve>& second,
    const kernel::Plane3& secondPlane, const LoftFlangeSpec& given) {
    using Out = kernel::Result<kernel::Shape>;
    LoftFlangeSpec spec = given;
    spec.radiusMm = std::max(spec.radiusMm, 0.01);
    if (spec.thicknessMm <= 0.0 || given.radiusMm < 0.0 || spec.gapMm <= 0.0) {
        return Out::Failure("The thickness and the gap must be positive, and the bend radius not negative");
    }
    if (spec.facets < 1 || spec.facets > 24) {
        return Out::Failure("A quarter turn can have 1 to 24 flat pieces");
    }
    auto low = Chain(first, true);
    auto high = Chain(second, true);
    if (!low || !high) {
        return Out::Failure(low ? high.error : low.error);
    }
    return Guarded("The lofted flange could not be made", [&] {
        const auto vec = [](const kernel::Vec3& v) { return gp_Vec(v.x, v.y, v.z); };
        const auto pnt = [](const kernel::Vec3& v) { return gp_Pnt(v.x, v.y, v.z); };
        const gp_Vec normal = vec(firstPlane.normal);
        const gp_Vec otherNormal = vec(secondPlane.normal);
        Sections sections;
        sections.origin = pnt(firstPlane.origin);
        sections.x = vec(firstPlane.xDir);
        sections.y = normal.Crossed(sections.x);
        const double height = gp_Vec(sections.origin, pnt(secondPlane.origin)).Dot(normal);
        if (!normal.IsParallel(otherNormal, 1.0e-6) || std::abs(height) < kLengthTolerance) {
            return Out::Failure("The two sketches must lie on parallel planes with some distance between them");
        }
        sections.up = normal * height;
        const gp_Vec otherX = vec(secondPlane.xDir);
        const gp_Vec otherY = otherNormal.Crossed(otherX);
        const auto inFirst = [&](const gp_Pnt2d& p) {
            const gp_Vec offset(sections.origin, pnt(secondPlane.origin).Translated(otherX * p.X() + otherY * p.Y()));
            return gp_Pnt2d(offset.Dot(sections.x), offset.Dot(sections.y));
        };
        const double sense = normal.Dot(otherNormal) > 0.0 ? 1.0 : -1.0;
        for (auto& piece : high.value) {
            piece = {inFirst(piece.from), inFirst(piece.to), inFirst(piece.center), piece.turn * sense};
        }
        const auto counterclockwise = [](std::vector<Piece> pieces) {
            double area = 0.0;
            for (const auto& piece : pieces) {
                area += piece.from.X() * piece.to.Y() - piece.to.X() * piece.from.Y();
                area += piece.IsLine() ? 0.0 : piece.Radius() * piece.Radius() * (piece.turn - std::sin(piece.turn));
            }
            if (area < 0.0) {
                std::reverse(pieces.begin(), pieces.end());
                std::transform(pieces.begin(), pieces.end(), pieces.begin(), [](const Piece& p) { return p.Reversed(); });
            }
            return pieces;
        };
        sections.first = counterclockwise(std::move(low.value));
        sections.second = counterclockwise(std::move(high.value));

        // The bends need some width at a sharp corner, and more of it the more the walls lean.
        const double skin = spec.radiusMm + (spec.outwards ? 0.0 : spec.thicknessMm);
        std::string error;
        for (const double larger : {1.1, 1.5, 2.5, 4.0}) {
            const auto sheet = Build(sections, spec, skin * larger);
            if (sheet) {
                kernel::Shape made = kernel::FromOcctShape(sheet.value);
                if (kernel::KernelAdapter::Validate(made).isValid) {
                    return Out::Success(std::move(made));
                }
            }
            if (error.empty()) {
                error = sheet ? "The sheet has faults. Use a smaller bend radius or thickness" : sheet.error;
            }
        }
        return Out::Failure(error);
    });
}

} // namespace spark3d::sheetmetal
