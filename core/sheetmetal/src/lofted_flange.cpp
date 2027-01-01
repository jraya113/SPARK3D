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

/// A section that bulges outwards everywhere, seen as its tangents. The flat pieces of the sheet touch
/// both sections along parallel tangents, so every one of them is exactly flat. An open section turns
/// one way only, from its first end to its last one.
class RoundSection {
public:
    /// `pieces` run counterclockwise. Sharp corners get the radius `corner`.
    static kernel::Result<RoundSection> From(const std::vector<Piece>& pieces, double corner, bool isOpen) {
        using Out = kernel::Result<RoundSection>;
        const std::string notRound = isOpen ? "Both sketches must turn one way only, like an arc or a U"
                                            : "Both sections must bulge outwards everywhere, like a circle or a rectangle";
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
                section.arcs_.push_back({start, piece.turn, piece.center, piece.Radius(), true});
            }
            const bool isLast = isOpen && i + 1 == pieces.size();
            const bool isCircle = piece.turn > kFullTurn - kAngleTolerance;
            const double turn = isLast || isCircle ? 0.0 : piece.Direction(true).Angle(next.Direction(false));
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
                                     piece.to.Translated(inwards * (corner / std::cos(0.5 * turn))), corner, false});
        }
        if (!isOpen) {
            return std::abs(total - kFullTurn) < 1.0e-3 ? Out::Success(std::move(section)) : Out::Failure(notRound);
        }
        if (total < 0.01) {
            return Out::Failure("A straight sketch needs no bends. Draw both sketches with a corner or an arc");
        }
        if (total > kFullTurn - 0.01) {
            return Out::Failure("An open sketch must turn by less than 360 degrees");
        }
        const gp_Vec2d run = pieces.front().Direction(false);
        section.start_ = PositiveAngle(std::atan2(-run.X(), run.Y()));
        section.turn_ = total;
        section.ends_ = {pieces.front().from, pieces.back().to};
        return Out::Success(std::move(section));
    }

    /// Of an open section: the normal at its first end, how far it turns from there, and both ends.
    [[nodiscard]] double Start() const { return start_; }
    [[nodiscard]] double Turn() const { return turn_; }
    [[nodiscard]] const std::array<gp_Pnt2d, 2>& Ends() const { return ends_; }

    /// The normals of the straight sides.
    [[nodiscard]] const std::vector<double>& Directions() const { return directions_; }

    /// Whether an arc of the sketch faces this way.
    [[nodiscard]] bool IsRoundAt(double direction) const {
        return std::any_of(arcs_.begin(), arcs_.end(), [&](const Arc& arc) {
            return arc.isDrawn && PositiveAngle(direction - arc.start) < arc.turn;
        });
    }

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
        bool isDrawn = false; // And not the bend at a sharp corner
    };
    std::vector<Arc> arcs_;
    std::vector<double> directions_;
    double start_ = 0.0;
    double turn_ = 0.0;
    std::array<gp_Pnt2d, 2> ends_;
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

/// The same for two open sections, which begin and end in the same directions.
std::vector<double> OpenFacetDirections(const RoundSection& a, const RoundSection& b, int facets) {
    std::vector<double> sides{0.0, a.Turn()}; // Seen from the first direction
    for (const RoundSection* section : {&a, &b}) {
        for (const double direction : section->Directions()) {
            const double at = PositiveAngle(direction - a.Start());
            if (at > 1.0e-4 && at < a.Turn() - 1.0e-4) {
                sides.push_back(at);
            }
        }
    }
    std::sort(sides.begin(), sides.end());
    std::vector<double> all{a.Start()};
    const double step = 0.5 * std::numbers::pi / facets;
    for (std::size_t i = 0; i + 1 < sides.size(); ++i) {
        const double wide = sides[i + 1] - sides[i];
        if (wide < 1.0e-6) {
            continue;
        }
        // Between two sharp corners, one bend is enough.
        const double middle = a.Start() + sides[i] + 0.5 * wide;
        const bool isRound = a.IsRoundAt(middle) || b.IsRoundAt(middle);
        const int parts = isRound ? std::max(1, static_cast<int>(std::ceil(wide / step - 1.0e-6))) : 1;
        for (int part = 1; part <= parts; ++part) {
            all.push_back(a.Start() + sides[i] + wide * part / parts);
        }
    }
    return all;
}

/// Where the tangents in neighboring directions meet: the corners of a polygon around the section.
/// Corner i lies between the directions i and i + 1. Nothing when a side of it would have no length.
/// An open section has its first end in front and its last one at the back.
std::optional<std::vector<gp_Pnt2d>> Corners(const RoundSection& section, const std::vector<double>& directions, bool isOpen) {
    std::vector<gp_Pnt2d> corners;
    if (isOpen) {
        corners.push_back(section.Ends()[0]);
    }
    for (std::size_t i = 0; i + (isOpen ? 1 : 0) < directions.size(); ++i) {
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
    if (isOpen) {
        corners.push_back(section.Ends()[1]);
    }
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const gp_Vec2d side = isOpen ? gp_Vec2d(corners[i], corners[i + 1])
                                     : gp_Vec2d(corners[(i + directions.size() - 1) % directions.size()], corners[i]);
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

/// Whether two sides of the polygon cross or touch, apart from neighbors.
bool RunsIntoItself(const std::vector<gp_Pnt2d>& ring) {
    const auto side = [](const gp_Pnt2d& a, const gp_Pnt2d& b, const gp_Pnt2d& p) {
        return gp_Vec2d(a, b).Crossed(gp_Vec2d(a, p));
    };
    const std::size_t count = ring.size();
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t j = i + 2; j < count; ++j) {
            const gp_Pnt2d& a = ring[i];
            const gp_Pnt2d& b = ring[i + 1];
            const gp_Pnt2d& c = ring[j];
            const gp_Pnt2d& d = ring[(j + 1) % count];
            const bool areNeighbors = i == 0 && j + 1 == count;
            if (!areNeighbors && side(a, b, c) * side(a, b, d) <= 0.0 && side(c, d, a) * side(c, d, b) <= 0.0) {
                return true;
            }
        }
    }
    return false;
}

/// The solid between the two polygons. Null when it could not be closed. The last side of an open one
/// only closes the solid. It need not be flat, so it is made of two triangles.
TopoDS_Shape SolidBetween(const Facets& facets, bool isOpen) {
    BRepBuilderAPI_Sewing sewing(1.0e-5);
    BRepBuilderAPI_MakePolygon bottom;
    BRepBuilderAPI_MakePolygon top;
    const std::size_t count = facets.low.size();
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t next = (i + 1) % count;
        bottom.Add(facets.low[i]);
        top.Add(facets.high[i]);
        if (isOpen && next == 0) {
            for (const auto& corner : {std::pair(facets.low[next], facets.high[next]), std::pair(facets.high[next], facets.high[i])}) {
                BRepBuilderAPI_MakePolygon half(facets.low[i], corner.first, corner.second, true);
                sewing.Add(BRepBuilderAPI_MakeFace(half.Wire(), true).Face());
            }
            continue;
        }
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
    bool areOpen = false;
};

kernel::Result<TopoDS_Shape> Thicken(bool isOpen, const std::vector<double>& directions, const Facets& exact,
                                     const TopoDS_Shape& solid, const kernel::Result<TopoDS_Shape>& ring,
                                     const Sections& sections, const LoftFlangeSpec& spec) {
    using Out = kernel::Result<TopoDS_Shape>;
    std::size_t widest = 0;
    double width = 0.0;
    for (std::size_t i = 0; !isOpen && i < directions.size(); ++i) {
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
    if (!isOpen) {
        sheet = CutAway(sheet, Seam(exact, widest, spec));
    }
    if (sheet.IsNull() || OnlySolid(sheet).IsNull()) {
        return Out::Failure(isOpen ? "The sheet does not hold together at its ends. Use a smaller bend radius"
                                   : "The seam does not fit on a flat piece. Use a smaller gap or fewer flat pieces");
    }
    return Out::Success(OnlySolid(sheet));
}

kernel::Result<TopoDS_Shape> Build(const Sections& sections, const LoftFlangeSpec& spec, double corner) {
    using Out = kernel::Result<TopoDS_Shape>;
    const bool isOpen = sections.areOpen;
    const auto first = RoundSection::From(sections.first, corner, isOpen);
    const auto second = RoundSection::From(sections.second, corner, isOpen);
    if (!first || !second) {
        return Out::Failure(first ? second.error : first.error);
    }
    if (isOpen) {
        const double off = PositiveAngle(first.value.Start() - second.value.Start());
        if (std::min(off, kFullTurn - off) > 1.0e-4 || std::abs(first.value.Turn() - second.value.Turn()) > 1.0e-4) {
            return Out::Failure("The ends of both sketches must point the same way, so that the sheet is flat there");
        }
    }
    const auto directions = isOpen ? OpenFacetDirections(first.value, second.value, spec.facets)
                                   : FacetDirections(first.value, second.value, spec.facets);
    const auto low = Corners(first.value, directions, isOpen);
    const auto high = Corners(second.value, directions, isOpen);
    if (!low || !high) {
        return Out::Failure("A side of a section is too short for its bends. Use fewer flat pieces or a smaller radius");
    }
    if (isOpen && (RunsIntoItself(*low) || RunsIntoItself(*high))) {
        return Out::Failure("A line between the ends of a sketch must not cross it");
    }
    // The sheet is made longer first, so that its ends can be cut level with the sketches.
    const double height = sections.up.Magnitude();
    double lean = 0.0;
    for (std::size_t i = 0; i < low->size(); ++i) {
        lean = std::max(lean, (*low)[i].Distance((*high)[i]) / height);
    }
    const double skin = spec.radiusMm + spec.thicknessMm;
    // Square ends of plates and bends reach this much less far on one of their sides.
    double sharpest = 0.5 * std::numbers::pi / spec.facets;
    for (std::size_t i = 0; isOpen && i + 1 < directions.size(); ++i) {
        sharpest = std::max(sharpest, directions[i + 1] - directions[i]);
    }
    const double setback = skin * std::tan(0.5 * sharpest);
    const double tilt = lean / std::hypot(1.0, lean);
    const double longer = (1.1 * (setback + spec.thicknessMm) * tilt + 0.1 * spec.thicknessMm) / height;
    Facets facets;
    Facets exact;
    for (std::size_t i = 0; i < low->size(); ++i) {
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
    const TopoDS_Shape solid = SolidBetween(facets, isOpen);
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
        // The bends of an open sheet, without the edges of the side that closes the solid
        const auto isBend = [&] {
            for (std::size_t i = 1; i + 1 < facets.low.size(); ++i) {
                if (crease.HasEnd(facets.low[i]) && crease.HasEnd(facets.high[i])) {
                    return true;
                }
            }
            return false;
        };
        if (isSide(crease.sides[0]) && isSide(crease.sides[1]) && (!isOpen || isBend())) {
            layout.faces.insert(crease.sides[0].face);
            layout.faces.insert(crease.sides[1].face);
            layout.bends.push_back(crease);
        }
    }
    if (layout.faces.size() != directions.size() || layout.bends.size() + (isOpen ? 1 : 0) != directions.size()) {
        return Out::Failure("Two flat pieces lie in one plane. Use another number of flat pieces");
    }
    const auto ring = CoverSolid(solid, cover, std::move(layout));
    if (!ring) {
        return ring;
    }

    return Thicken(isOpen, directions, exact, solid, ring, sections, spec);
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
    const bool areOpen = !low && !high && Chain(first, false) && Chain(second, false);
    if (areOpen) {
        low = Chain(first, false);
        high = Chain(second, false);
    } else if (!low || !high) {
        const std::string error = low ? high.error : low.error;
        const bool isMixed = low ? Chain(second, false).ok : high && Chain(first, false).ok;
        return Out::Failure(isMixed ? "One sketch is open. Close it, or open the other one too" : error);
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
        // An open section turns to the left, so that the inside lies on the same side as in a closed one.
        const auto turningLeft = [](std::vector<Piece> pieces) {
            double turn = 0.0;
            for (std::size_t i = 0; i < pieces.size(); ++i) {
                turn += pieces[i].turn;
                turn += i > 0 ? pieces[i - 1].Direction(true).Angle(pieces[i].Direction(false)) : 0.0;
            }
            if (turn < 0.0) {
                std::reverse(pieces.begin(), pieces.end());
                std::transform(pieces.begin(), pieces.end(), pieces.begin(), [](const Piece& p) { return p.Reversed(); });
            }
            return pieces;
        };
        sections.areOpen = areOpen;
        sections.first = areOpen ? turningLeft(std::move(low.value)) : counterclockwise(std::move(low.value));
        sections.second = areOpen ? turningLeft(std::move(high.value)) : counterclockwise(std::move(high.value));

        // The bends need some width at a sharp corner, and more of it the more the walls lean.
        const double skin = spec.radiusMm + (spec.outwards ? 0.0 : spec.thicknessMm);
        // A flat piece that is almost gone at one end can keep the sheet from being unfolded.
        std::string error;
        std::optional<kernel::Shape> usable;
        for (const double larger : {1.1, 1.5, 2.5, 4.0}) {
            const auto sheet = Build(sections, spec, skin * larger);
            if (sheet) {
                kernel::Shape made = kernel::FromOcctShape(sheet.value);
                if (kernel::KernelAdapter::Validate(made).isValid) {
                    if (const auto flat = Develop(made, {}); flat && MakeFlatPattern(flat.value)) {
                        return Out::Success(std::move(made));
                    }
                    if (!usable) {
                        usable = std::move(made);
                    }
                }
            }
            if (error.empty()) {
                error = sheet ? "The sheet has faults. Use a smaller bend radius or thickness" : sheet.error;
            }
        }
        return usable ? Out::Success(*usable) : Out::Failure(error);
    });
}

} // namespace spark3d::sheetmetal
