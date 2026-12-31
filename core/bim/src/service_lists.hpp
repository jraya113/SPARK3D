#pragma once

#include "spark3d/bim/schedules.hpp"

namespace spark3d::bim {

[[nodiscard]] Schedule RunList(const IfcDocument& building);     // Ducts and pipes by size, with their bends and branches
[[nodiscard]] Schedule DeviceList(const IfcDocument& building);  // Equipment
[[nodiscard]] Schedule CircuitList(const IfcDocument& building);

} // namespace spark3d::bim
