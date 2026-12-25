#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <utility>
#include <vector>

namespace spark3d::kernel {

// Solids made from sketches. `faces` stands for the flat profile faces of MakeProfileFaces, which
// all lie in one plane.

/// Like ExtrudeFaces, with side faces that lean by `taperDegrees`. A positive angle makes the solid
/// smaller with the distance, and its holes larger.
[[nodiscard]] Result<Shape> ExtrudeTapered(const Shape& faces, const Vec3& path, double taperDegrees);

/// How far a body reaches from `origin` along `direction`. Negative when it lies behind.
[[nodiscard]] double ReachAlong(const Shape& body, const Vec3& origin, const Vec3& direction);

/// The stretches along `direction`, from the nearest to the farthest, where the solids of `shape` lie.
/// Solids that touch make one stretch.
[[nodiscard]] std::vector<std::pair<double, double>> StretchesAlong(
    const Shape& shape, const Vec3& origin, const Vec3& direction);

/// True when the material of `body` stands around `at` on nearly all sides, like the walls of a tube,
/// seen across `axis`. The space between the flanges of a beam is open on one side.
[[nodiscard]] bool IsWalledIn(const Shape& body, const Vec3& at, const Vec3& axis);

/// Extrudes up to a face of `body`. A flat face counts as endless, any other must cover the profile.
[[nodiscard]] Result<Shape> ExtrudeToFace(
    const Shape& faces, const Vec3& direction, const Shape& body, int faceIndex, double taperDegrees = 0.0);

/// Extrudes up to where the space in front of the profile ends, or with `inside`, up to where the
/// material of `body` ends.
[[nodiscard]] Result<Shape> ExtrudeToNext(
    const Shape& faces, const Vec3& direction, const Shape& body, bool inside, double taperDegrees = 0.0);

/// One wire from the curves of a sketch. Fails unless they form a single chain without branches.
[[nodiscard]] Result<Shape> MakePath(const std::vector<ProfileCurve>& curves, const Plane3& plane);

/// One wire from edges of a body, under the same rule.
[[nodiscard]] Result<Shape> MakePathFromEdges(const Shape& body, const std::vector<int>& edgeIndices);

enum class SweepOrientation {
    FollowPath, // The profile turns with the path
    Parallel,   // The profile keeps its direction
};
[[nodiscard]] Result<Shape> SweepFaces(const Shape& faces, const Shape& path, SweepOrientation orientation);

/// A single point, which a loft can start or end in.
[[nodiscard]] Result<Shape> MakePointSection(const Vec3& at);

/// Joins sections, each a profile with one loop or a point, in the given order. `ruled` makes
/// straight pieces instead of one smooth body. The loft follows `centerline` unless that is null.
[[nodiscard]] Result<Shape> LoftSections(
    const std::vector<Shape>& sections, bool ruled, const Shape& centerline = {}, bool matched = false);

struct SketchRib {
    std::vector<ProfileCurve> curves; // An open chain
    Plane3 plane{};
    double thickness = 3.0;
    /// Grow within the sketch plane, or at a right angle to it.
    bool withinPlane = true;
    bool flipped = false; // Grow to the other side
    /// Makes the rib wider away from the sketch, on each side. Only for a rib that grows out of the sketch.
    double draftDegrees = 0.0;
};
/// The material of a rib that fills the space between its curves and the body. The ends of the
/// curves are lengthened until they meet the body.
[[nodiscard]] Result<Shape> MakeRibFromCurves(const Shape& body, const SketchRib& rib);

/// A solid that covers everything around `body` on the side of the plane that its normal points to.
[[nodiscard]] Result<Shape> SideOfPlane(const Plane3& plane, const Shape& body);

/// The same for an open line of a sketch, which cuts at a right angle to the sketch.
[[nodiscard]] Result<Shape> SideOfCurves(
    const std::vector<ProfileCurve>& curves, const Plane3& plane, const Shape& body);

/// A flat sheet that reaches past `body` on every side.
[[nodiscard]] Result<Shape> SheetOfPlane(const Plane3& plane, const Shape& body);

/// Sheets at a right angle to a sketch, through its curves and past `body` on both sides. A single
/// open line is lengthened until it leaves the body.
[[nodiscard]] Result<Shape> SheetOfCurves(
    const std::vector<ProfileCurve>& curves, const Plane3& plane, const Shape& body);

struct PathPoint {
    Vec3 at{};
    Vec3 direction{};
};
/// `count` points along a path from its start, `spacing` apart. 0 spreads them over the whole path.
[[nodiscard]] Result<std::vector<PathPoint>> PointsAlong(const Shape& path, int count, double spacing);

} // namespace spark3d::kernel
