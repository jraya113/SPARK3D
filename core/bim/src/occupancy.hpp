#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>

namespace spark3d::bim {

/// How many people the property "Occupancy" of a room says. Empty when it has none, or one that is no whole number.
[[nodiscard]] std::optional<int> OccupancyOf(const IfcElement& room);

} // namespace spark3d::bim
