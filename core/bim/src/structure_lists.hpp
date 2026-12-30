#pragma once

#include "spark3d/bim/schedules.hpp"

namespace spark3d::bim {

/// The reinforcement, or the parts of steel
[[nodiscard]] Schedule StructureList(const IfcDocument& building, bool bars);

} // namespace spark3d::bim
