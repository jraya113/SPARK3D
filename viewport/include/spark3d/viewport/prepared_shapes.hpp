#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::viewport {

/// Makes the triangles of parts before a view shows copies of them (kernel::PlaceCopy), on any thread. The views then draw
/// the copies without a wait. Only the last few parts are kept. PrepareForDisplay does the same for whole bodies.
void PrepareParts(const std::vector<kernel::Shape>& parts);

} // namespace spark3d::viewport
