#include "sheet_edge.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::sheetmetal {

namespace {

using kernel::Vec2;

double Cross(const Vec2& a, const Vec2& b) {
    return a.u * b.v - a.v * b.u;
}
double Dot(const Vec2& a, const Vec2& b) {
    return a.u * b.u + a.v * b.v;
}
Vec2 Along(const Vec2& from, const Vec2& way, double t) {
    return {from.u + way.u * t, from.v + way.v * t};
}
double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(b.u - a.u, b.v - a.v);
}
Vec2 Towards(const Vec2& a, const Vec2& b) {
    const double length = Distance(a, b);
    return {(b.u - a.u) / length, (b.v - a.v) / length};
}

kernel::ProfileCurve Line(const Vec2& a, const Vec2& b) {
    kernel::ProfileCurve curve;
    curve.points = {a, b};
    return curve;
}

/// The two edges seen along them. The way goes from the first sheet out of its edge and into the
/// second one, along the side of both that lies on its left.
struct Section {
    kernel::Plane3 plane;
    Vec2 second;           // Of the second edge. The first one is at the origin and leads along U
    Vec2 into{1.0, 0.0};   // The way into the second sheet
    double first = 0.0;    // The range that both edges have in common, along the first one
    double last = 0.0;
};

struct Route {
    std::vector<kernel::ProfileCurve> lines;
    double cutFirst = 0.0; // How far each sheet is cut back
    double cutSecond = 0.0;
};

kernel::Result<Section> Look(const SheetEdge& a, const SheetEdge& b) {
    using Out = kernel::Result<Section>;
    if (!a.along.IsParallel(b.along, kAngleTolerance)) {
        return Out::Failure("The two edges must be parallel");
    }
    if (std::abs(a.thickness - b.thickness) > 0.01 * a.thickness) {
        return Out::Failure("The two sheets must have the same thickness");
    }
    const gp_Vec left = a.along.Crossed(a.out).Normalized();
    const auto onLeft = [](const SheetEdge& edge, const gp_Vec& side) {
        return edge.At(0.0, 0.0, edge.up.Dot(side) > 0.0 ? 0.0 : -edge.thickness);
    };
    const gp_Pnt origin = onLeft(a, left);
    const gp_Pnt other = onLeft(b, a.along.Crossed(-b.out).Normalized());
    const gp_Vec offset(origin, other);
    Section section;
    const auto vector = [](const gp_Vec& v) { return kernel::Vec3{v.X(), v.Y(), v.Z()}; };
    section.plane = {{origin.X(), origin.Y(), origin.Z()}, vector(a.along), vector(a.out)};
    section.second = {offset.Dot(a.out), offset.Dot(left)};
    section.into = {-b.out.Dot(a.out), -b.out.Dot(left)};
    const double from = offset.Dot(a.along);
    const double to = from + b.length * b.along.Dot(a.along);
    section.first = std::max(0.0, std::min(from, to));
    section.last = std::min(a.length, std::max(from, to));
    if (section.last - section.first < kLengthTolerance) {
        return Out::Failure("The two edges do not lie beside each other");
    }
    return Out::Success(section);
}

kernel::Result<Route> Plan(const Section& s, double t, double radius, JoinShape shape) {
    using Out = kernel::Result<Route>;
    const Vec2 ahead{1.0, 0.0};
    const Vec2& end = s.second;
    // A turn to the left has its inside on the line itself, and one to the right the outside.
    const auto setback = [&](const Vec2& in, const Vec2& out) {
        const double turn = std::atan2(Cross(in, out), Dot(in, out));
        return std::tan(0.5 * std::abs(turn)) * (turn > 0.0 ? radius : radius + t);
    };
    std::vector<Vec2> corners;
    const double turn = std::atan2(Cross(ahead, s.into), Dot(ahead, s.into));
    if (std::abs(turn) > kAngleTolerance && std::abs(turn) < std::numbers::pi - kAngleTolerance) {
        // Where the two lines meet
        corners = {{end.u - s.into.u * end.v / s.into.v, 0.0}};
    } else if (std::abs(turn) <= kAngleTolerance) { // The sheets look at each other.
        if (std::abs(end.v) > kLengthTolerance) {
            const double middle = 0.5 * end.u;
            const double half = shape == JoinShape::Slanted ? 0.5 * std::abs(end.v) : 0.0;
            switch (shape) {
            case JoinShape::RightAngles:
            case JoinShape::Slanted: corners = {{middle - half, 0.0}, {middle + half, end.v}}; break;
            case JoinShape::EdgeToEdge: corners = {{0.0, 0.0}, end}; break;
            case JoinShape::FullRadius:
                return Out::Failure("One round bend only joins two sheets that lie above each other and end on the same side");
            }
        } else if (end.u < kLengthTolerance) {
            return Out::Failure("The two sheets already meet");
        }
    } else { // They lie above each other and end on the same side.
        const double height = end.v; // Not negative, see JoinEdges
        const double reach = std::max(0.0, end.u);
        if (shape == JoinShape::FullRadius) {
            if (0.5 * height < kSmallestRadius) {
                return Out::Failure("The two sheets lie too close together for a bend");
            }
            Route route;
            if (reach > kLengthTolerance) {
                route.lines.push_back(Line({}, {reach, 0.0}));
            }
            kernel::ProfileCurve arc;
            arc.kind = kernel::SketchCurveKind::Arc;
            arc.points = {{reach, 0.5 * end.v}, {reach, 0.0}, {reach, end.v}};
            route.lines.push_back(arc);
            if (reach - end.u > kLengthTolerance) {
                route.lines.push_back(Line({reach, end.v}, end));
            }
            return Out::Success(std::move(route));
        }
        if (shape != JoinShape::RightAngles) {
            return Out::Failure("Join sheets that lie above each other with right angles or with one round bend");
        }
        const double out = reach + setback(ahead, {0.0, 1.0}) + kLengthTolerance;
        corners = {{out, 0.0}, {out, end.v}};
    }

    Route route;
    const double spare = 0.5 * t;
    Vec2 start{};
    Vec2 finish = end;
    if (!corners.empty()) {
        const Vec2 second = corners.size() > 1 ? Towards(corners[0], corners[1]) : s.into;
        const Vec2 before = corners.size() > 1 ? second : ahead;
        const double back = setback(ahead, second);
        if (corners.front().u < back + kLengthTolerance) {
            start = {corners.front().u - back - spare, 0.0};
            route.cutFirst = -start.u;
        }
        const double behind = setback(before, s.into);
        const Vec2 toEnd{end.u - corners.back().u, end.v - corners.back().v};
        if (Dot(toEnd, s.into) < behind + kLengthTolerance) {
            finish = Along(corners.back(), s.into, behind + spare);
            route.cutSecond = Dot({finish.u - end.u, finish.v - end.v}, s.into);
        }
        if (corners.size() > 1 && Distance(corners[0], corners[1]) < back + behind + kLengthTolerance) {
            return Out::Failure("There is not enough room between the two sheets for the bends. Try a smaller bend "
                                "radius or another shape");
        }
    }
    corners.insert(corners.begin(), start);
    corners.push_back(finish);
    for (std::size_t i = 1; i < corners.size(); ++i) {
        route.lines.push_back(Line(corners[i - 1], corners[i]));
    }
    return Out::Success(std::move(route));
}

/// What has to go from a sheet that is cut back, with reliefs where it goes on beside the bend.
TopoDS_Shape CutBack(const TopoDS_Solid& solid, const SheetEdge& edge, double a1, double a2, double depth,
                     const JoinSpec& spec, const SheetMetalRule& rule) {
    if (depth <= 0.0) {
        return {};
    }
    std::vector<TopoDS_Shape> parts{Block(edge, a1, a2, -depth, 0.0, -edge.thickness, 0.0)};
    if (spec.relief != BendReliefType::None && rule.reliefWidthMm > 0.0 && rule.reliefDepthMm > 0.0) {
        const auto [low, high] = SpanBehind(solid, edge, depth);
        for (const auto& [end, side, beside] : {std::tuple(a1, -1.0, a1 - low), std::tuple(a2, 1.0, high - a2)}) {
            if (beside > kLengthTolerance) {
                parts.push_back(Relief(edge, spec.relief, end, side, std::min(rule.reliefWidthMm, beside), rule.reliefDepthMm, depth));
            }
        }
    }
    return JoinAll(parts);
}

} // namespace

kernel::Result<SheetJoin> SheetMetalEngine::JoinEdges(
    const kernel::Shape& first, const kernel::Shape& second, const JoinSpec& spec, const SheetMetalRule& rule) {
    using Out = kernel::Result<SheetJoin>;
    const TopoDS_Solid one = OnlySolid(kernel::OcctShape(first));
    const TopoDS_Solid other = second.IsNull() ? one : OnlySolid(kernel::OcctShape(second));
    if (one.IsNull() || other.IsNull()) {
        return Out::Failure("Each sheet must be one solid piece");
    }
    if (spec.radiusMm < 0.0) {
        return Out::Failure("The bend radius cannot be negative");
    }
    const ShapeMap edgesOne = SubShapes(one, TopAbs_EDGE);
    const ShapeMap edgesOther = SubShapes(other, TopAbs_EDGE);
    if (spec.firstEdge < 0 || spec.firstEdge >= edgesOne.Extent() || spec.secondEdge < 0 ||
        spec.secondEdge >= edgesOther.Extent() || (second.IsNull() && spec.firstEdge == spec.secondEdge)) {
        return Out::Failure("Select an edge of each sheet");
    }
    return Guarded("The sheets could not be joined", [&] {
        auto a = ReadEdge(one, TopoDS::Edge(edgesOne(spec.firstEdge + 1)));
        const auto b = ReadEdge(other, TopoDS::Edge(edgesOther(spec.secondEdge + 1)));
        if (!a || !b) {
            return Out::Failure(a ? b.error : a.error);
        }
        auto section = Look(a.value, b.value);
        if (section && section.value.second.v < 0.0) {
            // Seen from the other end, the second sheet lies to the left.
            a.value.origin = a.value.At(a.value.length, 0.0, 0.0);
            a.value.along.Reverse();
            section = Look(a.value, b.value);
        }
        if (!section) {
            return Out::Failure(section.error);
        }
        const double t = a.value.thickness;
        const double radius = std::max(spec.radiusMm, kSmallestRadius);
        const auto route = Plan(section.value, t, radius, spec.shape);
        if (!route) {
            return Out::Failure(route.error);
        }
        const Section& s = section.value;
        ContourSpec contour;
        contour.thicknessMm = t;
        contour.radiusMm = radius;
        contour.side = SheetSide::Right;
        contour.widthMm = s.last - s.first;
        kernel::Plane3 plane = s.plane;
        plane.origin = {plane.origin.x + plane.normal.x * s.first, plane.origin.y + plane.normal.y * s.first,
                        plane.origin.z + plane.normal.z * s.first};
        const auto strip = MakeContourFlange(route.value.lines, plane, contour);
        if (!strip) {
            return Out::Failure(strip.error);
        }

        const TopoDS_Shape cutOne = CutBack(one, a.value, s.first, s.last, route.value.cutFirst, spec, rule);
        // The same range along the second edge
        const double turn = b.value.along.Dot(a.value.along) > 0.0 ? 1.0 : -1.0;
        const double shift = gp_Vec(a.value.origin, b.value.origin).Dot(a.value.along);
        const double from = (s.first - shift) * turn;
        const double to = (s.last - shift) * turn;
        const TopoDS_Shape cutOther =
            CutBack(other, b.value, std::min(from, to), std::max(from, to), route.value.cutSecond, spec, rule);
        const TopoDS_Shape added = kernel::OcctShape(strip.value);
        const auto collides = [&](const TopoDS_Shape& sheet, const std::vector<TopoDS_Shape>& cuts) {
            TopoDS_Shape rest = sheet;
            for (const auto& cut : cuts) {
                rest = cut.IsNull() ? rest : CutAway(rest, cut);
            }
            return rest.IsNull() || VolumeOf(Overlap(rest, added)) > 1.0e-6 * VolumeOf(added) + 1.0e-6;
        };
        if (second.IsNull() ? collides(one, {cutOne, cutOther}) : collides(one, {cutOne}) || collides(other, {cutOther})) {
            return Out::Failure("The bend would run into the sheets. Select other edges or a smaller bend radius");
        }
        const auto wrap = [](const TopoDS_Shape& shape) { return shape.IsNull() ? kernel::Shape() : kernel::FromOcctShape(shape); };
        return Out::Success({wrap(cutOne), wrap(cutOther), strip.value});
    });
}

kernel::Result<SheetEdit> SheetMetalEngine::CutAcrossBends(
    const kernel::Shape& sheet, const kernel::Shape& tool, const UnfoldOptions& options) {
    using Out = kernel::Result<SheetEdit>;
    const auto flat = Unfold(sheet, options, {});
    if (!flat) {
        return Out::Failure(flat.error);
    }
    kernel::TopologyHistory cutting;
    const auto cut = kernel::KernelAdapter::Boolean(flat.value.sheet.shape, tool, kernel::BooleanOp::Cut, &cutting);
    if (!cut) {
        return Out::Failure(cut.error);
    }
    if (kernel::KernelAdapter::Validate(cut.value).solidCount != 1) {
        return Out::Failure("This would leave the sheet in several pieces");
    }
    auto folded = Refold(cut.value, flat.value.bends);
    if (!folded) {
        return folded;
    }
    folded.value.history = kernel::JoinHistories(kernel::JoinHistories(flat.value.sheet.history, cutting), folded.value.history);
    return folded;
}

} // namespace spark3d::sheetmetal
