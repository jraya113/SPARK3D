#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// Groups copies that PlaceCopy made, as MakeCompound does. The group takes its faces, edges, volume, size and check from
/// the originals, so that a chain of a hundred links is measured and checked as fast as one of them.
[[nodiscard]] Result<Shape> GroupCopies(const std::vector<Shape>& copies);

} // namespace spark3d::kernel
