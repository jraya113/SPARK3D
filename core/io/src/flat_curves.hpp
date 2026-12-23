#pragma once

#include "spark3d/io/io_types.hpp"

#include <vector>

/// Curves of 2D drawing files, and how blocks and groups move them (private to core/io).
namespace spark3d::io::detail {

/// x' = a x + c y + e, y' = b x + d y + f
struct FlatMove {
    double a = 1.0;
    double b = 0.0;
    double c = 0.0;
    double d = 1.0;
    double e = 0.0;
    double f = 0.0;

    [[nodiscard]] kernel::Vec2 operator()(const kernel::Vec2& p) const { return {a * p.u + c * p.v + e, b * p.u + d * p.v + f}; }
    /// First `inner`, then this one.
    [[nodiscard]] FlatMove After(const FlatMove& inner) const;
};

/// The curve after the move. Circles and arcs that become ellipses turn into splines.
[[nodiscard]] kernel::ProfileCurve Moved(const kernel::ProfileCurve& curve, const FlatMove& move);

/// The part of an ellipse from angle `from` over `sweep`, both in radians, as seen from its axes.
[[nodiscard]] kernel::ProfileCurve EllipseArc(const kernel::Vec2& center, const kernel::Vec2& along, const kernel::Vec2& across,
                                              double from, double sweep);

/// A sketch leaves out a control point that lies on the one before, which changes the curve. Then a
/// spline through points of the curve takes its place.
[[nodiscard]] kernel::ProfileCurve Sound(const kernel::ProfileCurve& curve);

} // namespace spark3d::io::detail
