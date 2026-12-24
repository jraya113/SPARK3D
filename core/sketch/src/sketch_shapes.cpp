#include "spark3d/sketch/sketch_shapes.hpp"

#include "sketch_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace spark3d::sketch {

using document::SketchConstraintKind;

namespace {

constexpr double kSmallest = 1.0e-6;

Vec2 Plus(const Vec2& a, const Vec2& b, double t = 1.0) {
    return {a.u + b.u * t, a.v + b.v * t};
}
Vec2 Minus(const Vec2& a, const Vec2& b) {
    return {a.u - b.u, a.v - b.v};
}
double Dot(const Vec2& a, const Vec2& b) {
    return a.u * b.u + a.v * b.v;
}
double Cross(const Vec2& a, const Vec2& b) {
    return a.u * b.v - a.v * b.u;
}
Vec2 Left(const Vec2& a) {
    return {-a.v, a.u};
}
/// Of length one, or to the right when `a` has no length.
Vec2 Unit(const Vec2& a) {
    const double length = std::hypot(a.u, a.v);
    return length > 0.0 ? Vec2{a.u / length, a.v / length} : Vec2{1.0, 0.0};
}
double Degrees(double radians) {
    return radians * 180.0 / std::numbers::pi;
}
double Radians(double degrees) {
    return degrees * std::numbers::pi / 180.0;
}
Vec2 Toward(double degrees) {
    return {std::cos(Radians(degrees)), std::sin(Radians(degrees))};
}
double AngleOf(const Vec2& a) {
    return Degrees(std::atan2(a.v, a.u));
}
double SignOf(double value) {
    return value < 0.0 ? -1.0 : 1.0;
}

/// From the direction of `from` to that of `to`, the shorter way round, in degrees.
double TurnBetween(const Vec2& from, const Vec2& to) {
    return Degrees(std::atan2(Cross(from, to), Dot(from, to)));
}

/// The center of the circle through three points. Nothing when they lie on one line.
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

/// How the next click is measured.
enum class Measure {
    Place,     // Where it is
    None,
    Polar,     // Length and direction from the click before
    Across,    // Only the length
    Box,       // Width and height from the click before
    Beside,    // Distance from the line through the two clicks before
    Bulge,     // Radius of the arc from the first to the second click
    Turn,      // Angle around the first click
    BesideArc, // Distance from the center arc of a slot
};

struct Step {
    Measure measure = Measure::None;
    double factor = 1.0; // From the distance of the click to the size that is shown
    const char* first = "";
    const char* second = "";
};

Step StepOf(Shape shape, std::size_t click) {
    constexpr const char* kLength = "Length";
    constexpr const char* kAngle = "Angle";
    constexpr const char* kWidth = "Width";
    constexpr const char* kDiameter = "Diameter";
    constexpr const char* kRadius = "Radius";
    const Step polar{Measure::Polar, 1.0, kLength, kAngle};
    const Step beside{Measure::Beside, 2.0, kWidth};
    if (click == 0) {
        return shape == Shape::CircleTangent || shape == Shape::ArcTangent ? Step{} : Step{Measure::Place, 1.0, "X", "Y"};
    }
    switch (shape) {
    case Shape::Line: return polar;
    case Shape::CircleCenter: return {Measure::Across, 2.0, kDiameter};
    case Shape::CircleTwoPoint: return {Measure::Across, 1.0, kDiameter};
    case Shape::Ellipse: return click == 1 ? polar : Step{Measure::Beside, 1.0, kWidth};
    case Shape::ArcThreePoint: return click == 1 ? polar : Step{Measure::Bulge, 1.0, kRadius};
    case Shape::ArcCenter: return click == 1 ? Step{Measure::Polar, 1.0, kRadius, kAngle} : Step{Measure::Turn, 1.0, kAngle};
    case Shape::RectTwoPoint: return {Measure::Box, 1.0, kWidth, "Height"};
    case Shape::RectCenter: return {Measure::Box, 2.0, kWidth, "Height"};
    case Shape::RectThreePoint: return click == 1 ? polar : Step{Measure::Beside, 1.0, kWidth};
    case Shape::RectThreePointCenter: return click == 1 ? Step{Measure::Polar, 2.0, kLength, kAngle} : beside;
    case Shape::SlotCenters:
    case Shape::SlotOverall:
    case Shape::SlotCenterPoint: return click == 1 ? polar : beside;
    case Shape::SlotThreePointArc:
        return click == 1 ? polar : click == 2 ? Step{Measure::Bulge, 1.0, kRadius} : Step{Measure::BesideArc, 2.0, kWidth};
    case Shape::SlotCenterArc:
        return click == 1   ? Step{Measure::Polar, 1.0, kRadius, kAngle}
               : click == 2 ? Step{Measure::Turn, 1.0, kAngle}
                            : Step{Measure::BesideArc, 2.0, kWidth};
    case Shape::Polygon: return {Measure::Polar, 2.0, kDiameter, kAngle};
    case Shape::CircleThreePoint:
    case Shape::CircleTangent:
    case Shape::ArcTangent: break;
    }
    return {};
}

/// Center and radius of the center arc of a slot.
std::optional<std::pair<Vec2, double>> CenterArcOf(Shape shape, const std::vector<Vec2>& clicks) {
    if (shape == Shape::SlotCenterArc) {
        return std::pair(clicks[0], Distance(clicks[0], clicks[1]));
    }
    const auto center = CenterThrough(clicks[0], clicks[2], clicks[1]);
    return center ? std::optional(std::pair(*center, Distance(*center, clicks[0]))) : std::nullopt;
}

/// Adds the pieces of a shape to an editor, within an edit.
class Drawing {
public:
    Drawing(SketchEditor& editor, const std::vector<SketchClick>& clicks, const std::vector<TypedSize>& typed)
        : editor_(editor), clicks_(clicks), typed_(typed) {}

    [[nodiscard]] Vec2 At(std::size_t click) const { return clicks_[click].at; }
    int Click(std::size_t click) { return last = editor_.PointFor(clicks_[click]); }

    void Relate(SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves, double value = 0.0) {
        relations_.push_back({0, kind, std::move(points), std::move(curves), value, false});
    }
    /// Adds what Relate and Size have collected.
    void Settle() { editor_.TryConstrainAll(std::exchange(relations_, {})); }
    /// Ties the curve to a point that was clicked to say how large it is.
    void KeepOn(std::size_t click, int curve) {
        if (clicks_[click].point != 0) {
            Relate(SketchConstraintKind::PointOnCurve, {clicks_[click].point}, {curve});
        }
    }
    void Touch(int a, int b) { Relate(SketchConstraintKind::Tangent, {}, {a, b}); }

    /// Adds a dimension of this kind if the size was typed.
    void Size(std::size_t click, std::size_t index, SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves) {
        if (const auto* size = Typed(click, index)) {
            relations_.push_back({0, kind, std::move(points), std::move(curves), size->value, false, size->formula});
        }
    }
    [[nodiscard]] const TypedSize* Typed(std::size_t click, std::size_t index) const {
        const auto found = std::find_if(typed_.begin(), typed_.end(),
                                        [&](const auto& t) { return t.click == click && t.index == index; });
        return found == typed_.end() ? nullptr : &*found;
    }

    /// Keeps a line level or upright when it was drawn that way, or at the angle that was typed.
    void Direct(int line, std::size_t click) {
        const auto points = document::GeometryOf(editor_.Data(), *document::FindCurve(editor_.Data(), line)).points;
        const Vec2 way = Minus(points[1], points[0]);
        const double length = std::hypot(way.u, way.v);
        // Also a line to a point that was there, such as the one that closes an outline. It would tilt otherwise when
        // another line gets longer. Where the direction follows already, Settle leaves this out.
        const bool isFree = clicks_[click].point != 0 || clicks_[click].curve == 0;
        if (isFree && std::abs(way.v) < 1.0e-9 * length) {
            Relate(SketchConstraintKind::Horizontal, {}, {line});
        } else if (isFree && std::abs(way.u) < 1.0e-9 * length) {
            Relate(SketchConstraintKind::Vertical, {}, {line});
        } else if (const auto* angle = Typed(click, 1)) {
            const int axis = editor_.AxisLine();
            if (auto size = editor_.DimensionOf({{}, {axis, line}, {}})) {
                // A formula only fits when the dimension measures the very angle that was typed.
                if (std::abs(size->constraint.value - angle->value) < 1.0e-6) {
                    size->constraint.formula = angle->formula;
                }
                relations_.push_back(size->constraint);
            }
        }
    }

    /// Four sides through these corners, the first from corner 0 to 1.
    std::array<int, 4> Sides(const std::array<int, 4>& corners) {
        std::array<int, 4> sides{};
        for (std::size_t i = 0; i < 4; ++i) {
            sides[i] = editor_.AddLine(corners[i], corners[(i + 1) % 4]);
        }
        return sides;
    }
    /// Keeps the center of a rectangle in its middle, with a construction line across it.
    void Center(int center, const std::array<int, 4>& corners) {
        const int across = editor_.AddLine(corners[0], corners[2], true);
        Relate(SketchConstraintKind::Midpoint, {center}, {across});
    }

    int last = 0;

private:
    SketchEditor& editor_;
    const std::vector<SketchClick>& clicks_;
    const std::vector<TypedSize>& typed_;
    std::vector<document::SketchConstraint> relations_;
};

constexpr const char* kTooSmall = "This shape has no size. Click further apart";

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

/// Continues a line or an arc without a corner.
/// The line or arc that ends at this point.
const document::SketchCurve* EndingAt(const document::SketchData& sketch, int point) {
    const auto found = std::find_if(sketch.curves.begin(), sketch.curves.end(), [&](const auto& c) {
        const bool isLine = c.kind == SketchCurveKind::Line && (c.points[0] == point || c.points[1] == point);
        const bool isArc = c.kind == SketchCurveKind::Arc && (c.points[1] == point || c.points[2] == point);
        return isLine || isArc;
    });
    return point == 0 || found == sketch.curves.end() ? nullptr : &*found;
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

} // namespace

std::optional<Vec2> DirectionBeyond(const document::SketchData& sketch, int point) {
    const auto* curve = EndingAt(sketch, point);
    if (!curve) {
        return std::nullopt;
    }
    const auto points = document::GeometryOf(sketch, *curve).points;
    if (curve->kind == SketchCurveKind::Line) {
        return Unit(curve->points[1] == point ? Minus(points[1], points[0]) : Minus(points[0], points[1]));
    }
    const bool atEnd = curve->points[2] == point;
    const Vec2 forward = Left(Unit(Minus(points[atEnd ? 2 : 1], points[0])));
    return atEnd ? forward : Vec2{-forward.u, -forward.v};
}

std::size_t ClicksOf(Shape shape) {
    switch (shape) {
    case Shape::Line:
    case Shape::CircleCenter:
    case Shape::CircleTwoPoint:
    case Shape::ArcTangent:
    case Shape::RectTwoPoint:
    case Shape::RectCenter:
    case Shape::Polygon: return 2;
    case Shape::SlotThreePointArc:
    case Shape::SlotCenterArc: return 4;
    default: return 3;
    }
}

std::vector<ShapeSize> SizesOf(Shape shape, const std::vector<Vec2>& clicks, const Vec2& at) {
    const Step step = StepOf(shape, clicks.size());
    const auto length = [&](double value) { return ShapeSize{step.first, false, step.factor * value}; };
    switch (step.measure) {
    case Measure::None: break;
    case Measure::Place: return {{step.first, false, at.u}, {step.second, false, at.v}};
    case Measure::Polar:
        return {length(Distance(clicks.back(), at)), {step.second, true, AngleOf(Minus(at, clicks.back()))}};
    case Measure::Across: return {length(Distance(clicks.back(), at))};
    case Measure::Box:
        return {length(std::abs(at.u - clicks.back().u)),
                {step.second, false, step.factor * std::abs(at.v - clicks.back().v)}};
    case Measure::Beside:
        return {length(std::abs(Dot(Minus(at, clicks[0]), Left(Unit(Minus(clicks[1], clicks[0]))))))};
    case Measure::Bulge: {
        const auto center = CenterThrough(clicks[0], at, clicks[1]);
        return {length(center ? Distance(*center, clicks[0]) : 0.0)};
    }
    case Measure::Turn:
        return {{step.first, true, std::abs(TurnBetween(Minus(clicks[1], clicks[0]), Minus(at, clicks[0])))}};
    case Measure::BesideArc: {
        const auto arc = CenterArcOf(shape, clicks);
        return {length(arc ? std::abs(Distance(at, arc->first) - arc->second) : 0.0)};
    }
    }
    return {};
}

std::optional<Vec2> PlaceOf(Shape shape, const std::vector<Vec2>& clicks, const Vec2& at,
                            const std::vector<std::optional<double>>& typed) {
    const Step step = StepOf(shape, clicks.size());
    const bool hasFirst = !typed.empty() && typed[0].has_value();
    const bool hasSecond = typed.size() > 1 && typed[1].has_value();
    const double first = hasFirst ? typed[0].value_or(0.0) : 0.0;
    const double second = hasSecond ? typed[1].value_or(0.0) : 0.0;
    const bool isLength = step.measure != Measure::Place && step.measure != Measure::Turn && step.measure != Measure::None;
    if ((isLength && hasFirst && first <= 0.0) || (step.measure == Measure::Box && hasSecond && second <= 0.0)) {
        return std::nullopt; // Nothing has such a size.
    }
    switch (step.measure) {
    case Measure::None: break;
    case Measure::Place: return Vec2{hasFirst ? first : at.u, hasSecond ? second : at.v};
    case Measure::Polar:
    case Measure::Across: {
        const Vec2 from = clicks.back();
        const Vec2 way = hasSecond ? Toward(second) : Unit(Minus(at, from));
        const double length = hasFirst ? first / step.factor : std::max(Dot(Minus(at, from), way), 0.0);
        return Plus(from, way, length);
    }
    case Measure::Box: {
        const Vec2 from = clicks.back();
        return Vec2{hasFirst ? from.u + SignOf(at.u - from.u) * first / step.factor : at.u,
                    hasSecond ? from.v + SignOf(at.v - from.v) * second / step.factor : at.v};
    }
    case Measure::Beside: {
        if (!hasFirst) {
            return at;
        }
        const Vec2 across = Left(Unit(Minus(clicks[1], clicks[0])));
        const double now = Dot(Minus(at, clicks[0]), across);
        return Plus(at, across, SignOf(now) * first / step.factor - now);
    }
    case Measure::Bulge: {
        if (!hasFirst) {
            return at;
        }
        const double half = 0.5 * Distance(clicks[0], clicks[1]);
        if (first < half - kSmallest) {
            return std::nullopt; // The ends are further apart than the circle is wide.
        }
        const Vec2 middle = Plus(clicks[0], Minus(clicks[1], clicks[0]), 0.5);
        const Vec2 across = Left(Unit(Minus(clicks[1], clicks[0])));
        const double now = Dot(Minus(at, middle), across);
        const double rest = std::sqrt(std::max(first * first - half * half, 0.0));
        return Plus(middle, across, SignOf(now) * (std::abs(now) > half ? first + rest : first - rest));
    }
    case Measure::Turn: {
        const Vec2 from = Minus(clicks[1], clicks[0]);
        const double radius = std::hypot(from.u, from.v);
        double turn = TurnBetween(from, Minus(at, clicks[0]));
        if (hasFirst) {
            if (first == 0.0 || std::abs(first) >= 360.0) {
                return std::nullopt;
            }
            turn = SignOf(turn) * first;
        }
        return Plus(clicks[0], Toward(AngleOf(from) + turn), radius);
    }
    case Measure::BesideArc: {
        const auto arc = CenterArcOf(shape, clicks);
        if (!hasFirst || !arc) {
            return at;
        }
        const double now = Distance(at, arc->first) - arc->second;
        return Plus(arc->first, Unit(Minus(at, arc->first)), arc->second + SignOf(now) * first / step.factor);
    }
    }
    return at;
}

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
