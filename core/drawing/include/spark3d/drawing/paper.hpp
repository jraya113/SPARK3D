#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::drawing {

using kernel::Vec2;
using kernel::Vec3;

/// A line, a circle, an arc or any other curve on the paper.
struct Curve {
    enum class Kind { Line,
                      Arc,
                      Polyline };
    Kind kind = Kind::Line;
    std::vector<Vec2> points; // For an arc, points along it
    Vec2 center{};
    double radius = 0.0;
    double start = 0.0; // Angle in radians, counter-clockwise from the right
    double sweep = 0.0; // Always positive. A full circle has 2 pi
};

[[nodiscard]] Curve Line(const Vec2& from, const Vec2& to);
[[nodiscard]] Curve Arc(const Vec2& center, double radius, double start, double sweep);
/// The same curve somewhere else.
[[nodiscard]] Curve Moved(Curve curve, const Vec2& by);

enum class Align { Left,
                   Center,
                   Right };

} // namespace spark3d::drawing
