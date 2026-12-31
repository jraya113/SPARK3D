#pragma once

#include "spark3d/bim/point2.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace spark3d::bim {

/// Counterclockwise triangles between the points, as even as possible (Delaunay). Empty when all points are on one line.
/// The time grows with the square of their number.
[[nodiscard]] std::vector<std::array<std::uint32_t, 3>> TrianglesBetween(const std::vector<Point2>& points);

} // namespace spark3d::bim
