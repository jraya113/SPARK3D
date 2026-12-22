#pragma once

#include "component_models.hpp"

#include "spark3d/electronics/circuit.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>

namespace spark3d::electronics {

/// The chip of a component that can run a program, or nothing.
[[nodiscard]] std::optional<std::string> ChipOf(const Component& component);

/// Adds a microcontroller to the circuit. `number` makes its names unique. `pinCount` gives the
/// number of pins on each connection, and pins on one of their own are left out.
void AddController(
    Circuit& circuit,
    const Component& component,
    const Firmware& firmware,
    std::vector<unsigned char> program,
    int number,
    const std::map<std::string, int>& pinCount,
    const std::function<std::string(const Pin&)>& node);

} // namespace spark3d::electronics
