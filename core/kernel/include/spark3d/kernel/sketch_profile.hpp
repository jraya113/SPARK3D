#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

enum class SketchCurveKind {
    Line,   // points: start, end
    Circle, // points: center
    Arc,    // points: center, start, end; counter-clockwise from start to end
    Spline, // points: at least two that the curve passes through
    Ellipse, // points: center, end of one half axis; `radius` is the length of the other
    ControlSpline, // points: at least two that pull the curve; it starts and ends on the first and last one
};

/// A curve in sketch coordinates.
struct ProfileCurve {
    SketchCurveKind kind = SketchCurveKind::Line;
    std::vector<Vec2> points;
    double radius = 0.0; // Circle and Ellipse only
};

/// Where two curves cross or touch, in no fixed order. Curves that lie on each other give nothing.
[[nodiscard]] std::vector<Vec2> IntersectCurves(const ProfileCurve& a, const ProfileCurve& b);

/// Points along a curve from its start to its end, close enough to draw it. A spline through many
/// points gets more pieces than `segments`.
[[nodiscard]] std::vector<Vec2> SampleCurve(const ProfileCurve& curve, int segments = 48);

/// The flat faces that the curves enclose on `plane`. A loop inside another one is a hole, and a
/// loop inside a hole is filled again. Curves may cross; loose ends are ignored.
[[nodiscard]] Result<Shape> MakeProfileFaces(
    const std::vector<ProfileCurve>& curves, const Plane3& plane);

/// Solids from every face in `faces`, moved along `path`.
[[nodiscard]] Result<Shape> ExtrudeFaces(const Shape& faces, const Vec3& path);

/// Solids from every face in `faces`, turned around `axis`. Fails when the axis runs through a face.
[[nodiscard]] Result<Shape> RevolveFaces(const Shape& faces, const Axis3& axis, double angleDegrees);

} // namespace spark3d::kernel
