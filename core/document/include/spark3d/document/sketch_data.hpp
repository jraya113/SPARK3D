#pragma once

#include "spark3d/kernel/sketch_profile.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::document {

/// The contents of a 2D sketch. Curves share points by ID, which keeps their ends together.
struct SketchPoint {
    int id = 0;
    kernel::Vec2 at{};
    bool fixed = false; // Projected from the model, or the origin, so the solver must not move it
};

struct SketchCurve {
    int id = 0;
    kernel::SketchCurveKind kind = kernel::SketchCurveKind::Line;
    std::vector<int> points; // IDs, in the order given by SketchCurveKind
    double radius = 0.0;     // Circle, or the second half axis of an ellipse
    bool construction = false;
    bool fixed = false;
    std::string sourceBodyId; // The edge that a projected curve follows
    std::string sourceEdgeId;
};

enum class SketchConstraintKind {
    Coincident,        // 2 points
    PointOnCurve,      // 1 point, 1 curve
    Horizontal,        // 1 line, or 2 points
    Vertical,          // 1 line, or 2 points
    Parallel,          // 2 lines
    Perpendicular,     // 2 lines
    Tangent,           // 2 curves
    Concentric,        // 2 circles or arcs
    Equal,             // 2 lines, or 2 circles or arcs
    Symmetric,         // 2 points, 1 line
    Distance,          // 2 points
    PointLineDistance, // 1 point, 1 line
    Angle,             // 2 lines, in degrees
    Diameter,          // 1 circle or arc
    Midpoint,          // 1 point, 1 line
    Fixed,             // 1 point that stays where it is, or 1 circle that keeps its size
};

struct SketchConstraint {
    int id = 0;
    SketchConstraintKind kind = SketchConstraintKind::Coincident;
    std::vector<int> points;
    std::vector<int> curves;
    double value = 0.0;   // Distance, PointLineDistance, Angle and Diameter
    bool flipped = false; // Angle: measured against the reversed direction of the first line
    std::string formula{}; // When not empty, the document computes `value` from it
};

/// Text as part of a profile. The outlines are saved with it, so that it looks the same on a
/// computer without its font.
struct SketchText {
    int id = 0;
    int anchor = 0; // The point at the start of the base line
    std::string text;
    std::string font;
    double height = 10.0;
    double angleDegrees = 0.0;
    std::vector<kernel::ProfileCurve> outlines; // Seen from the anchor, before turning. Lines and splines
};

struct SketchData {
    std::vector<SketchPoint> points;
    std::vector<SketchCurve> curves;
    std::vector<SketchConstraint> constraints;
    std::vector<SketchText> texts;
    int nextId = 1;
};

/// Moves the geometry to where its constraints want it. Returns the reason when that fails.
using SketchSolveFunction = std::function<std::string(SketchData&)>;

[[nodiscard]] const SketchPoint* FindPoint(const SketchData& sketch, int id);
[[nodiscard]] const SketchCurve* FindCurve(const SketchData& sketch, int id);

/// The curve with the positions of its points filled in.
[[nodiscard]] kernel::ProfileCurve GeometryOf(const SketchData& sketch, const SketchCurve& curve);

/// The outlines of a text at its place in the sketch.
[[nodiscard]] std::vector<kernel::ProfileCurve> OutlinesOf(const SketchData& sketch, const SketchText& text);

/// Every curve that bounds a profile: all but the construction lines, and the texts.
[[nodiscard]] std::vector<kernel::ProfileCurve> ProfileOf(const SketchData& sketch);

/// True when the curves of the profile join up, so that they enclose something.
[[nodiscard]] bool IsClosedProfile(const SketchData& sketch);

/// Names one of the areas that a sketch encloses, so that it is found again after the sketch changed.
struct AreaRef {
    kernel::Vec2 inside{}; // Some point within it
    /// The IDs of the curves and texts around it, sorted. Negative when the area lies on the right of
    /// the curve, seen along it.
    std::vector<int> border;

    friend bool operator==(const AreaRef& a, const AreaRef& b) {
        return a.inside.u == b.inside.u && a.inside.v == b.inside.v && a.border == b.border;
    }
};

struct SketchArea {
    AreaRef ref;
    kernel::Shape face;
    double size = 0.0; // In mm²
    bool filled = false; // Part of the whole profile, and not a hole in it
};

/// The smallest areas that the profile encloses. They do not overlap.
[[nodiscard]] kernel::Result<std::vector<SketchArea>> AreasOf(const SketchData& sketch, const kernel::Plane3& plane);

/// The place in `areas` of the one that `ref` names, or -1. The curves around it decide, then the point.
[[nodiscard]] int FindArea(
    const std::vector<SketchArea>& areas, const kernel::Plane3& plane, const AreaRef& ref);

/// The faces of the chosen areas. Without any, those of the whole profile, where a loop inside
/// another one is a hole.
[[nodiscard]] kernel::Result<kernel::Shape> ProfileFaces(
    const SketchData& sketch, const kernel::Plane3& plane, const std::vector<AreaRef>& chosen);

/// Points that no curve or text uses, which mark places such as those of holes. Leaves out projected ones.
[[nodiscard]] std::vector<kernel::Vec2> LoosePointsOf(const SketchData& sketch);

/// Empty when every ID in the sketch exists and is unique, otherwise what is wrong.
[[nodiscard]] std::string CheckSketch(const SketchData& sketch);

} // namespace spark3d::document
