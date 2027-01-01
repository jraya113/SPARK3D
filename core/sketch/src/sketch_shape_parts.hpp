#pragma once

#include "spark3d/sketch/sketch_shapes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// Private to core/sketch: how the shapes of a sketch are drawn from clicks and sizes.
namespace spark3d::sketch::shapes {

using document::SketchConstraintKind;

inline constexpr double kSmallest = 1.0e-6;

inline Vec2 Plus(const Vec2& a, const Vec2& b, double t = 1.0) {
    return {a.u + b.u * t, a.v + b.v * t};
}

inline Vec2 Minus(const Vec2& a, const Vec2& b) {
    return {a.u - b.u, a.v - b.v};
}

inline double Dot(const Vec2& a, const Vec2& b) {
    return a.u * b.u + a.v * b.v;
}

inline double Cross(const Vec2& a, const Vec2& b) {
    return a.u * b.v - a.v * b.u;
}

inline Vec2 Left(const Vec2& a) {
    return {-a.v, a.u};
}

/// Of length one, or to the right when `a` has no length.
Vec2 Unit(const Vec2& a);

inline double Degrees(double radians) {
    return radians * 180.0 / std::numbers::pi;
}

inline double Radians(double degrees) {
    return degrees * std::numbers::pi / 180.0;
}

inline Vec2 Toward(double degrees) {
    return {std::cos(Radians(degrees)), std::sin(Radians(degrees))};
}

inline double AngleOf(const Vec2& a) {
    return Degrees(std::atan2(a.v, a.u));
}

/// From the direction of `from` to that of `to`, the shorter way round, in degrees.
inline double TurnBetween(const Vec2& from, const Vec2& to) {
    return Degrees(std::atan2(Cross(from, to), Dot(from, to)));
}

/// The center of the circle through three points. Nothing when they lie on one line.
std::optional<Vec2> CenterThrough(const Vec2& a, const Vec2& b, const Vec2& c);

/// Center and radius of the center arc of a slot.
std::optional<std::pair<Vec2, double>> CenterArcOf(Shape shape, const std::vector<Vec2>& clicks);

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

inline constexpr const char* kTooSmall = "This shape has no size. Click further apart";

/// Continues a line or an arc without a corner.
/// The line or arc that ends at this point.
const document::SketchCurve* EndingAt(const document::SketchData& sketch, int point);

EditError DrawRectangle(SketchEditor& editor, Drawing& draw, Shape shape);
EditError DrawStraightSlot(SketchEditor& editor, Drawing& draw, Shape shape);
EditError DrawArcSlot(SketchEditor& editor, Drawing& draw, Shape shape);
EditError DrawPolygon(SketchEditor& editor, Drawing& draw, const ShapeOptions& options);

} // namespace spark3d::sketch::shapes
