#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <compare>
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

/// A curve that bounds an area, and the side that the area lies on.
struct AreaBorder {
    int curve = 0;     // The place in the profile
    bool left = false; // On the left of the curve as it runs from its start to its end

    friend auto operator<=>(const AreaBorder&, const AreaBorder&) = default;
};

/// One of the smallest areas that the curves of a profile enclose. A ring is an area with a hole.
struct ProfileArea {
    Shape face;
    Vec2 inside; // Some point within it
    double size = 0.0; // In mm²
    std::vector<AreaBorder> border; // Sorted
    bool filled = false; // Part of the whole profile, and not a hole in it
};

/// The areas that the curves divide the plane into. They do not overlap.
[[nodiscard]] Result<std::vector<ProfileArea>> FindProfileAreas(
    const std::vector<ProfileCurve>& curves, const Plane3& plane);

/// True when a point of the sketch lies in one of its areas, or on the border.
[[nodiscard]] bool IsInArea(const Shape& area, const Plane3& plane, const Vec2& point);

/// The faces as one shape. Areas that touch become one face.
[[nodiscard]] Result<Shape> JoinAreas(const std::vector<Shape>& faces);

/// Solids from every face in `faces`, moved along `path`.
[[nodiscard]] Result<Shape> ExtrudeFaces(const Shape& faces, const Vec3& path);

/// Solids from every face in `faces`, turned around `axis`. Fails when the axis runs through a face.
[[nodiscard]] Result<Shape> RevolveFaces(const Shape& faces, const Axis3& axis, double angleDegrees);

} // namespace spark3d::kernel
