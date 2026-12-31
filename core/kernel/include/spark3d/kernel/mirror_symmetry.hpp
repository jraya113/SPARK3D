#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::kernel {

/// Whether the shape has a plane that divides it into two halves that are mirror images of each other. The opposite
/// hand of such a part is the same part again, only turned. False as well when that cannot be found out.
[[nodiscard]] bool HasMirrorPlane(const Shape& shape);

} // namespace spark3d::kernel
