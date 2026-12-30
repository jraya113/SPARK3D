#pragma once

#include "spark3d/bim/point2.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace spark3d::bim {

/// Positive when the loop is counterclockwise.
[[nodiscard]] double AreaOf(const Loop& loop);

/// Counterclockwise triangles that fill the first loop and leave out the others, which are holes in it.
/// The points are numbered through all loops.
[[nodiscard]] std::vector<std::array<std::uint32_t, 3>> TrianglesOf(const std::vector<Loop>& loops);

} // namespace spark3d::bim
