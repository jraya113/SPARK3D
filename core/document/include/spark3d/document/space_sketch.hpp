#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

struct FeatureNode;

// A sketch whose points lie anywhere in space.

/// Keeps a point on an edge of a body. 0 is the start of the edge and 1 its end.
struct EdgeAnchor {
    std::string bodyId;
    std::string edgeId;
    double at = 0.0;
};

struct SpacePoint {
    int id = 0;
    kernel::Vec3 at{};
    bool fixed = false;
    std::optional<EdgeAnchor> anchor{};
    double bend = 0.0; // Radius that rounds the corner of two straight lines. 0 is sharp
};

enum class SpaceCurveKind { Line, Spline };

/// A line has two points. A spline goes through all of its points, and is closed when it ends at its
/// first one.
struct SpaceCurve {
    int id = 0;
    SpaceCurveKind kind = SpaceCurveKind::Line;
    std::vector<int> points{};
    bool construction = false;
};

enum class SpaceRule {
    AlongX,
    AlongY,
    AlongZ,
    Parallel,
    Perpendicular,
    EqualLength,
    Length,  // `value` is in millimeters
    Angle,   // `value` is in degrees
    Tangent, // The spline `a` leaves its end in the direction of the line `b`
};
/// `a` and `b` are curves. Rules about a single line leave `b` at 0.
struct SpaceConstraint {
    int id = 0;
    SpaceRule rule = SpaceRule::AlongX;
    int a = 0;
    int b = 0;
    double value = 0.0;
    std::string formula{};
};

struct SpaceSketch {
    std::vector<SpacePoint> points;
    std::vector<SpaceCurve> curves;
    std::vector<SpaceConstraint> constraints;
    int nextId = 1;
};

/// Moves the points to where the constraints want them. Returns the reason when that fails.
using SpaceSolveFunction = std::function<std::string(SpaceSketch&)>;

[[nodiscard]] const SpacePoint* FindPoint(const SpaceSketch& sketch, int id);
[[nodiscard]] SpacePoint* FindPoint(SpaceSketch& sketch, int id);
[[nodiscard]] const SpaceCurve* FindCurve(const SpaceSketch& sketch, int id);
[[nodiscard]] bool HasSize(SpaceRule rule);
[[nodiscard]] bool NeedsTwoCurves(SpaceRule rule);

/// What is wrong with the sketch, or nothing.
[[nodiscard]] std::string CheckSpaceSketch(const SpaceSketch& sketch);
/// Takes out points and curves with everything that needs them, and points that no curve uses any more.
void Remove(SpaceSketch& sketch, const std::vector<int>& ids);

/// The lines of the sketch without its construction lines, one wire for each that hangs together.
[[nodiscard]] kernel::Result<kernel::Shape> CurvesOf(const SpaceSketch& sketch);

/// The line of a sketch or 3D sketch as one wire, for sweeps and everything else that follows it.
[[nodiscard]] kernel::Result<kernel::Shape> PathOf(const FeatureNode& sketch);
/// The section of a loft that a sketch draws: a flat face or a point, or lines for a surface.
[[nodiscard]] kernel::Result<kernel::Shape> LoftSectionOf(const FeatureNode& sketch, bool forSurface);

[[nodiscard]] std::string SerializeSpaceSketch(const SpaceSketch& sketch);
[[nodiscard]] kernel::Result<SpaceSketch> ParseSpaceSketch(std::string_view text);

} // namespace spark3d::document
