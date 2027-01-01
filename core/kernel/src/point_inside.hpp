#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <gp_Pnt.hxx>

#include <optional>

namespace spark3d::kernel {

/// A place within the material of a solid, away from its faces. None when the solid is too thin for it.
[[nodiscard]] std::optional<gp_Pnt> PointInside(const Shape& solid);

} // namespace spark3d::kernel
