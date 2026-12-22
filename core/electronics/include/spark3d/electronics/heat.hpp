#pragma once

#include "spark3d/electronics/circuit.hpp"
#include "spark3d/electronics/device.hpp"

#include <string>
#include <vector>

namespace spark3d::electronics {

/// How much heat one component makes, on average.
struct ComponentHeat {
    std::string reference;
    double watts = 0.0;
};

struct DeviceHeat {
    std::vector<ComponentHeat> components; // Those that make heat, the hottest first
    /// Chips whose own heat the simulation cannot tell apart, and what they make together.
    /// Empty when there is only one such chip, because the rest of the power is then its heat.
    std::vector<std::string> unknown;
    double unknownWatts = 0.0;
    std::vector<std::string> movers; // Motors, whose heat is not known because most of their power is movement
};

[[nodiscard]] DeviceHeat HeatOf(const Device& device, const CircuitResult& result);

/// How well a circuit board carries heat along its surface, in W/(m K). `coverage` is the share of
/// each layer that is copper, from 0 to 1. A layer is 35 µm thick.
[[nodiscard]] double BoardConductivity(double thicknessMm, int copperLayers, double coverage);

} // namespace spark3d::electronics
