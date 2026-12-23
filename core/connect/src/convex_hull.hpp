#pragma once

#include "spark3d/kernel/mesh_shape.hpp"

#include <vector>

namespace spark3d::connect {

/// The smallest shape without hollows around the points. Empty when they all lie in one plane.
[[nodiscard]] kernel::Triangles ConvexHull(const std::vector<kernel::Vec3>& points);

/// The corners of the smallest outline without hollows, counter-clockwise.
[[nodiscard]] std::vector<kernel::Vec2> ConvexOutline(std::vector<kernel::Vec2> points);

} // namespace spark3d::connect
