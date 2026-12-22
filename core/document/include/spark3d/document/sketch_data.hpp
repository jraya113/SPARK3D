#pragma once

#include "spark3d/kernel/sketch_profile.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// The contents of a 2D sketch. Curves share points by ID, which keeps their ends together.
struct SketchPoint {
    int id = 0;
    kernel::Vec2 at{};
    bool fixed = false; // Projected from the model, so the solver must not move it
};

struct SketchCurve {
    int id = 0;
    kernel::SketchCurveKind kind = kernel::SketchCurveKind::Line;
    std::vector<int> points; // IDs, in the order given by SketchCurveKind
    double radius = 0.0;     // Circle only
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
};

struct SketchConstraint {
    int id = 0;
    SketchConstraintKind kind = SketchConstraintKind::Coincident;
    std::vector<int> points;
    std::vector<int> curves;
    double value = 0.0;   // Distance, PointLineDistance, Angle and Diameter
    bool flipped = false; // Angle: measured against the reversed direction of the first line
};

struct SketchData {
    std::vector<SketchPoint> points;
    std::vector<SketchCurve> curves;
    std::vector<SketchConstraint> constraints;
    int nextId = 1;
};

[[nodiscard]] const SketchPoint* FindPoint(const SketchData& sketch, int id);
[[nodiscard]] const SketchCurve* FindCurve(const SketchData& sketch, int id);

/// The curve with the positions of its points filled in.
[[nodiscard]] kernel::ProfileCurve GeometryOf(const SketchData& sketch, const SketchCurve& curve);

/// Every curve that bounds a profile: all but the construction lines.
[[nodiscard]] std::vector<kernel::ProfileCurve> ProfileOf(const SketchData& sketch);

/// Empty when every ID in the sketch exists and is unique, otherwise what is wrong.
[[nodiscard]] std::string CheckSketch(const SketchData& sketch);

} // namespace spark3d::document
