#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

struct FilledHoles {
    Shape shape;
    int holes = 0;               // How many were filled
    std::vector<int> faceIndices; // The new index of every face, or -1 for a face of a filled hole
};

/// Fills the round holes and slots that are at most this long and wide, in mm, so that calculations
/// need not follow each of them. Holes that meet others or end in an edge stay.
[[nodiscard]] Result<FilledHoles> FillSmallHoles(const Shape& shape, double largest);

} // namespace spark3d::kernel
