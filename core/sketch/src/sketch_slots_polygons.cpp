#include "sketch_geometry.hpp"
#include "sketch_shape_parts.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// Rectangles, slots, and polygons.
namespace spark3d::sketch::shapes {

EditError DrawRectangle(SketchEditor& editor, Drawing& draw, Shape shape) {
    const Vec2 first = draw.At(0);
    const Vec2 second = draw.At(1);
    std::array<int, 4> corners{};
    std::array<int, 4> sides{};
    const auto add = [&](const Vec2& at) { return editor.AddPoint(at); };
    if (shape == Shape::RectTwoPoint || shape == Shape::RectCenter) {
        const Vec2 start = shape == Shape::RectCenter ? Plus(first, Minus(first, second)) : first;
        if (std::abs(second.u - start.u) < kSmallest || std::abs(second.v - start.v) < kSmallest) {
            return kTooSmall;
        }
        const int begin = draw.Click(0);
        corners[0] = shape == Shape::RectCenter ? add(start) : begin;
        corners[1] = add({second.u, start.v});
        corners[2] = draw.Click(1);
        corners[3] = add({start.u, second.v});
        sides = draw.Sides(corners);
        for (std::size_t i = 0; i < 4; ++i) {
            draw.Relate(i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical, {}, {sides[i]});
        }
        if (shape == Shape::RectCenter) {
            draw.Center(begin, corners);
        }
        draw.Size(1, 0, SketchConstraintKind::Distance, {corners[0], corners[1]}, {});
        draw.Size(1, 1, SketchConstraintKind::Distance, {corners[1], corners[2]}, {});
        return {};
    }
    const Vec2 along = Minus(second, first);
    const Vec2 across = Left(Unit(along));
    const double wide = Dot(Minus(draw.At(2), first), across);
    if (std::hypot(along.u, along.v) < kSmallest || std::abs(wide) < kSmallest) {
        return kTooSmall;
    }
    int center = 0;
    if (shape == Shape::RectThreePoint) {
        corners = {draw.Click(0), draw.Click(1), add(Plus(second, across, wide)), add(Plus(first, across, wide))};
        draw.last = 0;
    } else {
        center = draw.Click(0);
        const Vec2 back = Minus(first, along);
        corners = {add(Plus(back, across, -wide)), add(Plus(second, across, -wide)), add(Plus(second, across, wide)),
                   add(Plus(back, across, wide))};
    }
    sides = draw.Sides(corners);
    draw.Relate(SketchConstraintKind::Perpendicular, {}, {sides[0], sides[1]});
    draw.Relate(SketchConstraintKind::Parallel, {}, {sides[0], sides[2]});
    draw.Relate(SketchConstraintKind::Parallel, {}, {sides[1], sides[3]});
    if (center != 0) {
        draw.Center(center, corners);
    }
    draw.Direct(sides[0], 1);
    draw.Size(1, 0, SketchConstraintKind::Distance, {corners[0], corners[1]}, {});
    draw.Size(2, 0, SketchConstraintKind::Distance, {corners[1], corners[2]}, {});
    return {};
}

EditError DrawStraightSlot(SketchEditor& editor, Drawing& draw, Shape shape) {
    const Vec2 a = draw.At(0);
    const Vec2 b = draw.At(1);
    const Vec2 way = Unit(Minus(b, a));
    const double radius = std::abs(Dot(Minus(draw.At(2), a), Left(way)));
    const double length = Distance(a, b);
    if (length < kSmallest || radius < kSmallest) {
        return "A slot needs a length and a width";
    }
    int centerA = 0;
    int centerB = 0;
    int begin = 0;
    int end = 0;
    if (shape == Shape::SlotOverall) {
        if (2.0 * radius > length - kSmallest) {
            return "The slot must be longer than it is wide";
        }
        begin = draw.Click(0);
        end = draw.Click(1);
        centerA = editor.AddPoint(Plus(a, way, radius));
        centerB = editor.AddPoint(Plus(b, way, -radius));
    } else {
        begin = draw.Click(0);
        centerB = draw.Click(1);
        centerA = shape == Shape::SlotCenterPoint ? editor.AddPoint(Plus(a, way, -length)) : begin;
    }
    draw.last = 0;
    const SlotSides slot = editor.AddSlotAround(centerA, centerB, radius);
    if (shape == Shape::SlotOverall) {
        for (const auto& [point, arc] : {std::pair(begin, slot.capA), {end, slot.capB}}) {
            draw.Relate(SketchConstraintKind::PointOnCurve, {point}, {slot.middle});
            draw.Relate(SketchConstraintKind::PointOnCurve, {point}, {arc});
        }
        draw.Size(1, 0, SketchConstraintKind::Distance, {begin, end}, {});
    } else {
        if (shape == Shape::SlotCenterPoint) {
            draw.Relate(SketchConstraintKind::Midpoint, {begin}, {slot.middle});
        }
        draw.Size(1, 0, SketchConstraintKind::Distance, {begin, centerB}, {});
    }
    draw.Direct(slot.middle, 1);
    draw.Size(2, 0, SketchConstraintKind::Diameter, {}, {slot.capA});
    return {};
}

EditError DrawArcSlot(SketchEditor& editor, Drawing& draw, Shape shape) {
    const std::vector<Vec2> clicks{draw.At(0), draw.At(1), draw.At(2)};
    const auto arc = CenterArcOf(shape, clicks);
    if (!arc) {
        return "The three points lie on one line";
    }
    const auto [center, radius] = *arc;
    const double half = std::abs(Distance(draw.At(3), center) - radius);
    if (half < kSmallest) {
        return "A slot needs a length and a width";
    }
    if (half > radius - kSmallest) {
        return "The slot is too wide for the radius of its arc";
    }
    int middle = 0;
    int a = 0;
    int b = 0;
    Vec2 from{};
    Vec2 to{};
    bool isLeft = false;
    if (shape == Shape::SlotCenterArc) {
        middle = draw.Click(0);
        a = draw.Click(1);
        b = draw.Click(2);
        from = clicks[1];
        to = clicks[2];
        double turn = TurnBetween(Minus(from, center), Minus(to, center));
        if (const auto* angle = draw.Typed(2, 0); angle && std::abs(angle->value) > 180.0) {
            turn = -turn;
        }
        isLeft = turn >= 0.0;
    } else {
        a = draw.Click(0);
        b = draw.Click(1);
        middle = editor.AddPoint(center);
        from = clicks[0];
        to = clicks[1];
        isLeft = Cross(Minus(clicks[2], from), Minus(to, from)) > 0.0;
    }
    draw.last = 0;
    if (middle == a || middle == b || a == b) {
        return "An arc needs three different points";
    }
    if (!isLeft) { // Arcs run counter-clockwise.
        std::swap(a, b);
        std::swap(from, to);
    }
    const auto at = [&](const Vec2& point, double r) {
        return editor.AddPoint(Plus(center, Unit(Minus(point, center)), r));
    };
    const int outerA = at(from, radius + half);
    const int outerB = at(to, radius + half);
    const int innerA = at(from, radius - half);
    const int innerB = at(to, radius - half);
    const int spokeA = editor.AddLine(middle, a, true);
    editor.AddLine(middle, b, true);
    const int outer = editor.AddArc(middle, outerA, outerB);
    const int inner = editor.AddArc(middle, innerA, innerB);
    const int capA = editor.AddArc(a, innerA, outerA);
    const int capB = editor.AddArc(b, outerB, innerB);
    for (const int cap : {capA, capB}) {
        draw.Touch(cap, outer);
        draw.Touch(cap, inner);
    }
    if (shape == Shape::SlotCenterArc) {
        draw.Size(1, 0, SketchConstraintKind::Distance, document::FindCurve(editor.Data(), spokeA)->points, {});
    } else {
        draw.Size(1, 0, SketchConstraintKind::Distance, {a, b}, {});
        draw.Size(2, 0, SketchConstraintKind::Distance, document::FindCurve(editor.Data(), spokeA)->points, {});
    }
    draw.Size(3, 0, SketchConstraintKind::Diameter, {}, {capA});
    return {};
}

EditError DrawPolygon(SketchEditor& editor, Drawing& draw, const ShapeOptions& options) {
    const Vec2 center = draw.At(0);
    const double radius = Distance(center, draw.At(1));
    const int sides = options.sides;
    if (sides < 3 || sides > 120 || radius < kSmallest) {
        return "A polygon has from 3 to 120 sides and a size";
    }
    const int middle = draw.Click(0);
    const double step = 360.0 / sides;
    const double out = options.circumscribed ? radius / std::cos(Radians(0.5 * step)) : radius;
    const double start = AngleOf(Minus(draw.At(1), center)) - (options.circumscribed ? 0.5 * step : 0.0);
    std::vector<int> points;
    for (int i = 0; i < sides; ++i) {
        points.push_back(i == 0 && !options.circumscribed ? draw.Click(1)
                                                          : editor.AddPoint(Plus(center, Toward(start + step * i), out)));
    }
    draw.last = 0;
    const int circle = editor.AddCircle(middle, radius, true);
    std::vector<int> lines;
    for (std::size_t i = 0; i < points.size(); ++i) {
        lines.push_back(editor.AddLine(points[i], points[(i + 1) % points.size()]));
    }
    if (options.circumscribed) {
        for (const int line : lines) {
            draw.Touch(circle, line);
        }
    } else {
        for (const int point : points) {
            draw.Relate(SketchConstraintKind::PointOnCurve, {point}, {circle});
        }
    }
    for (std::size_t i = 1; i < lines.size(); ++i) {
        draw.Relate(SketchConstraintKind::Equal, {}, {lines[0], lines[i]});
    }
    draw.Size(1, 0, SketchConstraintKind::Diameter, {}, {circle});
    return {};
}

} // namespace spark3d::sketch::shapes
