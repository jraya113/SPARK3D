#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/surface_blend.hpp"

namespace spark3d::kernel {

/// Where a bridge curve meets a line, and how it leaves it.
struct BridgeEnd {
    Shape line;                                  // An edge, or edges that form one line
    double at = 1.0;                             // The part of its length: 0 is its start and 1 its end
    bool turned = false;                         // Leaves the other way. By itself it leaves past the nearer end
    Smoothness smoothness = Smoothness::Curvature;
    double tension = 1.0;                        // How far the curve keeps to its first direction, from 0.05 to 5
};
/// One smooth curve from one line to the other, as a wire.
[[nodiscard]] Result<Shape> BridgeCurve(const BridgeEnd& from, const BridgeEnd& to);

/// An edge of a body as a line for the functions here. It runs as PointOnEdge counts.
[[nodiscard]] Result<Shape> EdgeAsLine(const Shape& body, int edge);
/// The place at this part of the length of a line.
[[nodiscard]] Result<Vec3> PointOnLine(const Shape& line, double at);

} // namespace spark3d::kernel
