#pragma once

#include "spark3d/machining/machine.hpp"

#include <vector>

namespace spark3d::machining {

struct MillSetup;
struct FlatSetup;

/// Popular hobby machines with what their makers publish. What a maker does not say stays unknown.
/// Only machines whose controller is known to understand the programs are in it.
[[nodiscard]] const std::vector<Machine>& KnownMachines();

/// Lowers the speeds that the machine of a setup cannot reach. A slower spindle also gets a slower feed, so that each
/// edge cuts as much as before. Returns how many operations it changed.
int SlowDownToMachine(MillSetup& setup);
int SlowDownToMachine(FlatSetup& setup);

} // namespace spark3d::machining
