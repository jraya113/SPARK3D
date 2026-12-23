#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// The solid that surfaces close in together. Parts of them that stick out do not matter.
[[nodiscard]] Result<Shape> SpaceBetween(const std::vector<Shape>& surfaces);

/// The solid that surfaces close in together with the outside of `body`, without what the body fills.
[[nodiscard]] Result<Shape> SpaceBeside(const Shape& body, const std::vector<Shape>& surfaces);

/// The pieces of `body` on the side of the surfaces that their normals point to, or on the other one.
[[nodiscard]] Result<Shape> PiecesBehind(const Shape& body, const std::vector<Shape>& surfaces, bool otherSide);

} // namespace spark3d::kernel
