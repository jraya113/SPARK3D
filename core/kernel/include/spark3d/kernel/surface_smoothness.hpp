#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/surface_blend.hpp"

#include <optional>
#include <vector>

namespace spark3d::kernel {

struct SmoothnessLimits {
    double gap = 0.01;            // In mm. Faces that are further apart don't meet
    double angleDegrees = 0.1;    // More is no longer tangent
    double bend = 0.05;           // More than this part of the stronger bend is another bend
    double nearby = 0.5;          // In mm. Open edges that are closer than this belong together
};

/// A place where two faces meet, or nearly do. It takes the worst of many points along the edge.
struct Seam {
    int body = 0;      // The place of the first face's body in the list
    int face = -1;
    int edge = -1;     // Of the first body
    int otherBody = 0;
    int otherFace = -1;
    double gap = 0.0;          // In mm
    double angleDegrees = 0.0; // 0 when one face goes straight on into the other
    double bendChange = 0.0;   // Between the bends across the edge, in 1/mm
    std::optional<Smoothness> smoothness; // Nothing when there is a gap
    std::vector<Vec3> line;    // Along the edge
};

/// Looks at every edge between two faces of the bodies, and at open edges that lie close together.
[[nodiscard]] Result<std::vector<Seam>> CheckSmoothness(const std::vector<Shape>& bodies, const SmoothnessLimits& limits);

} // namespace spark3d::kernel
