#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <vector>

namespace spark3d::bim {

/// The footprint of each wall with a form, cut where it meets others: walls whose ends are at the same place get a
/// joint along the line between their corners, and a wall that ends at the side of another one ends at its face. Empty
/// for all other parts.
[[nodiscard]] std::vector<std::vector<Vec3>> JoinWalls(const std::vector<IfcElement>& elements);

} // namespace spark3d::bim
