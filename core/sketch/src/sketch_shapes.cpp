#include "spark3d/sketch/sketch_shapes.hpp"

#include "sketch_geometry.hpp"
#include "sketch_shape_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace spark3d::sketch::shapes {

namespace {

EditError DrawCircle(SketchEditor& editor, Drawing& draw, Shape shape) {
    int circle = 0;
    if (shape == Shape::CircleCenter) {
        const int center = draw.Click(0);
        circle = editor.AddCircle(center, Distance(draw.At(0), draw.At(1)));
        draw.KeepOn(1, circle);
        draw.last = 0;
    } else if (shape == Shape::CircleTwoPoint) {
        const int a = draw.Click(0);
        const int b = draw.Click(1);
        const int center = editor.AddPoint(Plus(draw.At(0), Minus(draw.At(1), draw.At(0)), 0.5));
        circle = editor.AddCircle(center, 0.5 * Distance(draw.At(0), draw.At(1)));
        draw.Relate(SketchConstraintKind::Midpoint, {center}, {editor.AddLine(a, b, true)});
        draw.Relate(SketchConstraintKind::PointOnCurve, {b}, {circle});
    } else {
        const auto center = CenterThrough(draw.At(0), draw.At(1), draw.At(2));
        if (!center) {
            return "The three points lie on one line";
        }
        circle = editor.AddCircle(editor.AddPoint(*center), Distance(*center, draw.At(0)));
        for (std::size_t i = 0; i < 3; ++i) {
            draw.Relate(SketchConstraintKind::PointOnCurve, {draw.Click(i)}, {circle});
        }
    }
    draw.Size(1, 0, SketchConstraintKind::Diameter, {}, {circle});
    return {};
}

/// The circle that touches three lines nearest to where they were clicked.
EditError DrawTangentCircle(SketchEditor& editor, Drawing& draw, const std::vector<SketchClick>& clicks) {
    std::array<Vec2, 3> from{};
    std::array<Vec2, 3> normal{};
    for (std::size_t i = 0; i < 3; ++i) {
        const auto* line = document::FindCurve(editor.Data(), clicks[i].curve);
        if (!line || line->kind != SketchCurveKind::Line) {
            return "Click three lines for the circle to touch";
        }
        const auto ends = document::GeometryOf(editor.Data(), *line).points;
        from[i] = ends[0];
        normal[i] = Left(Unit(Minus(ends[1], ends[0])));
    }
    // The center is as far from each line, on one side of it or the other.
    double best = std::numeric_limits<double>::max();
    Vec2 center{};
    double radius = 0.0;
    for (int sides = 0; sides < 4; ++sides) {
        const std::array<double, 3> sign{1.0, sides & 1 ? -1.0 : 1.0, sides & 2 ? -1.0 : 1.0};
        // n[i] . c - sign[i] r = n[i] . from[i]
        std::array<std::array<double, 4>, 3> rows{};
        for (std::size_t i = 0; i < 3; ++i) {
            rows[i] = {normal[i].u, normal[i].v, -sign[i], Dot(normal[i], from[i])};
        }
        const auto determinant = [&](std::size_t a, std::size_t b, std::size_t c) {
            return rows[0][a] * (rows[1][b] * rows[2][c] - rows[1][c] * rows[2][b]) -
                   rows[0][b] * (rows[1][a] * rows[2][c] - rows[1][c] * rows[2][a]) +
                   rows[0][c] * (rows[1][a] * rows[2][b] - rows[1][b] * rows[2][a]);
        };
        const double whole = determinant(0, 1, 2);
        if (std::abs(whole) < 1.0e-9) {
            continue;
        }
        const Vec2 c{determinant(3, 1, 2) / whole, determinant(0, 3, 2) / whole};
        const double r = determinant(0, 1, 3) / whole;
        double away = 0.0;
        for (std::size_t i = 0; i < 3; ++i) {
            away += Distance(Plus(c, normal[i], -sign[i] * r), clicks[i].at);
        }
        if (std::abs(r) > kSmallest && away < best) {
            best = away;
            center = c;
            radius = std::abs(r);
        }
    }
    if (radius == 0.0) {
        return "No circle touches these three lines";
    }
    const int circle = editor.AddCircle(editor.AddPoint(center), radius);
    for (const auto& click : clicks) {
        draw.Touch(circle, click.curve);
    }
    return {};
}

EditError DrawArc(SketchEditor& editor, Drawing& draw, Shape shape) {
    int arc = 0;
    if (shape == Shape::ArcThreePoint) {
        const auto center = CenterThrough(draw.At(0), draw.At(2), draw.At(1));
        if (!center) {
            return "The three points lie on one line";
        }
        const int start = draw.Click(0);
        const int end = draw.Click(1);
        const int middle = editor.AddPoint(*center);
        // Arcs run counter-clockwise.
        const bool turnsLeft = Cross(Minus(draw.At(2), draw.At(0)), Minus(draw.At(1), draw.At(0))) > 0.0;
        arc = turnsLeft ? editor.AddArc(middle, start, end) : editor.AddArc(middle, end, start);
        draw.KeepOn(2, arc);
        draw.Size(1, 0, SketchConstraintKind::Distance, {start, end}, {});
        if (const auto* radius = draw.Typed(2, 0)) {
            draw.Relate(SketchConstraintKind::Diameter, {}, {arc}, 2.0 * radius->value);
        }
        return {};
    }
    const int center = draw.Click(0);
    const int start = draw.Click(1);
    const int end = draw.Click(2);
    if (center == start || start == end || center == end) {
        return "An arc needs three different points";
    }
    double turn = TurnBetween(Minus(draw.At(1), draw.At(0)), Minus(draw.At(2), draw.At(0)));
    if (const auto* angle = draw.Typed(2, 0); angle && std::abs(angle->value) > 180.0) {
        turn = -turn; // The longer way round
    }
    arc = turn >= 0.0 ? editor.AddArc(center, start, end) : editor.AddArc(center, end, start);
    if (const auto* radius = draw.Typed(1, 0)) {
        draw.Relate(SketchConstraintKind::Diameter, {}, {arc}, 2.0 * radius->value);
    }
    return {};
}

EditError DrawTangentArc(SketchEditor& editor, Drawing& draw, const SketchClick& start, bool square) {
    const auto* before = EndingAt(editor.Data(), start.point);
    const auto beyond = DirectionBeyond(editor.Data(), start.point);
    if (!before || !beyond) {
        return "Click the end of a line or an arc first";
    }
    const int curve = before->id;
    const bool isLine = before->kind == SketchCurveKind::Line;
    const Vec2 chord = Minus(draw.At(1), draw.At(0));
    Vec2 way = *beyond;
    if (square) {
        way = Dot(chord, Left(way)) >= 0.0 ? Left(way) : Vec2{way.v, -way.u};
    }
    const double side = Dot(chord, Left(way));
    if (std::abs(side) < 1.0e-6 * std::hypot(chord.u, chord.v)) {
        return "This continues the line straight on. Click to one side of it";
    }
    const double reach = Dot(chord, chord) / (2.0 * side); // To the center, to the left
    const int center = editor.AddPoint(Plus(draw.At(0), Left(way), reach));
    const int end = draw.Click(1);
    const int arc = reach > 0.0 ? editor.AddArc(center, start.point, end) : editor.AddArc(center, end, start.point);
    if (!square) {
        draw.Touch(curve, arc);
    } else if (isLine) {
        draw.Relate(SketchConstraintKind::PointOnCurve, {center}, {curve}); // The line points at the center.
    }
    return {};
}

} // namespace

Vec2 Unit(const Vec2& a) {
    const double length = std::hypot(a.u, a.v);
    return length > 0.0 ? Vec2{a.u / length, a.v / length} : Vec2{1.0, 0.0};
}

std::optional<Vec2> CenterThrough(const Vec2& a, const Vec2& b, const Vec2& c) {
    const Vec2 p = Minus(b, a);
    const Vec2 q = Minus(c, a);
    const double cross = 2.0 * Cross(p, q);
    if (std::abs(cross) < 1.0e-9 * (1.0 + Distance(a, b) * Distance(a, c))) {
        return std::nullopt;
    }
    const double pp = Dot(p, p);
    const double qq = Dot(q, q);
    return Vec2{a.u + (q.v * pp - p.v * qq) / cross, a.v + (p.u * qq - q.u * pp) / cross};
}

const document::SketchCurve* EndingAt(const document::SketchData& sketch, int point) {
    const auto found = std::find_if(sketch.curves.begin(), sketch.curves.end(), [&](const auto& c) {
        const bool isLine = c.kind == SketchCurveKind::Line && (c.points[0] == point || c.points[1] == point);
        const bool isArc = c.kind == SketchCurveKind::Arc && (c.points[1] == point || c.points[2] == point);
        return isLine || isArc;
    });
    return point == 0 || found == sketch.curves.end() ? nullptr : &*found;
}

} // namespace spark3d::sketch::shapes

namespace spark3d::sketch {

using namespace shapes;
using document::SketchConstraintKind;

EditError DrawShape(SketchEditor& editor, Shape shape, const std::vector<SketchClick>& clicks, const ShapeOptions& options,
                    const std::vector<TypedSize>& typed, int* last) {
    if (clicks.size() != ClicksOf(shape)) {
        return "The shape needs more clicks";
    }
    Drawing draw(editor, clicks, typed);
    const auto pieces = [&]() -> EditError {
        const bool hasSize = shape == Shape::CircleTangent || Distance(clicks[0].at, clicks[1].at) >= kSmallest;
        if (!hasSize) {
            return kTooSmall;
        }
        switch (shape) {
        case Shape::Line: {
            const int start = draw.Click(0);
            const int end = draw.Click(1);
            if (start == end) {
                return kTooSmall;
            }
            const int line = editor.AddLine(start, end);
            draw.Direct(line, 1);
            draw.Size(1, 0, SketchConstraintKind::Distance, {start, end}, {});
            return {};
        }
        case Shape::CircleCenter:
        case Shape::CircleTwoPoint:
        case Shape::CircleThreePoint: return DrawCircle(editor, draw, shape);
        case Shape::CircleTangent: return DrawTangentCircle(editor, draw, clicks);
        case Shape::Ellipse: {
            const Vec2 way = Unit(Minus(clicks[1].at, clicks[0].at));
            const double wide = std::abs(Dot(Minus(clicks[2].at, clicks[0].at), Left(way)));
            if (wide < kSmallest) {
                return kTooSmall;
            }
            const int center = draw.Click(0);
            const int along = draw.Click(1);
            editor.AddEllipse(center, along, wide);
            draw.Size(1, 0, SketchConstraintKind::Distance, {center, along}, {});
            draw.last = 0;
            return {};
        }
        case Shape::ArcThreePoint:
        case Shape::ArcCenter: return DrawArc(editor, draw, shape);
        case Shape::ArcTangent: return DrawTangentArc(editor, draw, clicks[0], options.square);
        case Shape::RectTwoPoint:
        case Shape::RectThreePoint:
        case Shape::RectCenter:
        case Shape::RectThreePointCenter: return DrawRectangle(editor, draw, shape);
        case Shape::SlotCenters:
        case Shape::SlotOverall:
        case Shape::SlotCenterPoint: return DrawStraightSlot(editor, draw, shape);
        case Shape::SlotThreePointArc:
        case Shape::SlotCenterArc: return DrawArcSlot(editor, draw, shape);
        case Shape::Polygon: return DrawPolygon(editor, draw, options);
        }
        return {};
    };
    const auto error = editor.Edit([&]() -> EditError {
        const int firstNew = editor.Data().nextId;
        if (auto problem = pieces(); !problem.empty()) {
            return problem;
        }
        draw.Settle();
        if (!options.construction && !options.centerline) {
            return {};
        }
        std::vector<int> solid;
        for (const auto& curve : editor.Data().curves) {
            if (curve.id >= firstNew && !curve.construction) {
                solid.push_back(curve.id);
            }
        }
        return options.centerline && shape == Shape::Line ? editor.ToggleCenterline(solid) : editor.ToggleConstruction(solid);
    });
    if (last) {
        *last = error.empty() ? draw.last : 0;
    }
    return error;
}

} // namespace spark3d::sketch
