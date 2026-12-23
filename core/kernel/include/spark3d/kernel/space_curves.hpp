#pragma once

#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <vector>

namespace spark3d::kernel {

// Curves that lie anywhere in space. Each function gives a compound of wires, one for every line
// that hangs together.

/// A straight line between two points, or a smooth curve through all of them. A smooth curve whose
/// first and last points are the same is closed.
struct SpaceLine {
    std::vector<Vec3> points;
    bool smooth = false;
    std::optional<Vec3> startDirection{}; // Which way a smooth curve runs at its ends
    std::optional<Vec3> endDirection{};
};
/// Rounds the corner of two straight lines that meet there.
struct SpaceBend {
    Vec3 at{};
    double radius = 1.0;
};
[[nodiscard]] Result<Shape> MakeSpaceCurves(const std::vector<SpaceLine>& lines, const std::vector<SpaceBend>& bends);

/// A line that winds around an axis. It starts at `radius` from it, turned by `startDegrees`.
[[nodiscard]] Result<Shape> MakeHelixCurve(const HelixSpec& helix, double radius, double startDegrees);

enum class CurveProjection {
    AlongDirection, // Only what the curve meets first
    ClosestPoint,   // Each point goes the shortest way
};
/// Curves laid on faces of a body. `direction` may point either way.
[[nodiscard]] Result<Shape> ProjectOnFaces(const Shape& curves, const Shape& body, const std::vector<int>& faces,
                                           CurveProjection how, const Vec3& direction);

/// Where two sets of faces cross. Bodies, faces and flat profile faces all work.
[[nodiscard]] Result<Shape> CrossingCurves(const Shape& a, const Shape& b);

/// Some faces of a body as one shape.
[[nodiscard]] Result<Shape> FacesOf(const Shape& body, const std::vector<int>& faces);
/// A square in the plane that is large enough to cut through all of `body`.
[[nodiscard]] Result<Shape> PlaneAcross(const Plane3& plane, const Shape& body);

/// The curves as one wire. Fails when they do not form one line without branches.
[[nodiscard]] Result<Shape> AsPath(const Shape& curves);
/// Moves with the edge: 0 is its start and 1 its end.
[[nodiscard]] Result<Vec3> PointOnEdge(const Shape& body, int edge, double fraction);
/// Points along each edge, close enough to draw it.
[[nodiscard]] std::vector<std::vector<Vec3>> SampleEdges(const Shape& curves);
[[nodiscard]] double LengthOf(const Shape& curves);

/// Fills a closed line with a surface, flat if the line is.
[[nodiscard]] Result<Shape> PatchCurve(const Shape& curves);

} // namespace spark3d::kernel
