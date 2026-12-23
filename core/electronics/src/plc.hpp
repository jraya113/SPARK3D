#pragma once

#include "spark3d/electronics/circuit.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace spark3d::electronics {

/// How a programmable logic controller is called where other components have the name of a chip.
inline constexpr std::string_view kPlcChip = "plc";

/// Whether a component is a programmable logic controller: it says so, and it has terminals of one.
[[nodiscard]] bool IsPlc(const Component& component);

/// The place in the memory of the controller that a terminal belongs to, such as "QX0.0" for one
/// named "Q0.0", "DO0" or "%QX0.0". Nothing for other terminals.
[[nodiscard]] std::optional<std::string> PlcPlace(std::string_view terminal);

/// Checks a program. Empty when it can run, otherwise what is wrong.
[[nodiscard]] std::string CheckPlcProgram(std::string_view text);

/// How often the task that runs most often starts, in seconds. The program must be a good one.
[[nodiscard]] double PlcInterval(std::string_view text);

/// Adds the controller to the circuit. See AddController.
void AddPlc(
    Circuit& circuit,
    const Component& component,
    const Firmware& firmware,
    int number,
    const std::map<std::string, int>& pinCount,
    const std::function<std::string(const Pin&)>& node);

} // namespace spark3d::electronics
