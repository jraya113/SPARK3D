#pragma once

#include "component_models.hpp"

#include <map>
#include <string>

namespace spark3d::electronics {

/// Finds what a signal reaches. Two devices can be joined by wires, and it gets from one end of a
/// wire to the other.
class JoinedNodes {
public:
    JoinedNodes(const Circuit& circuit, const Device& device);
    /// The same name for all nodes that wires join.
    [[nodiscard]] std::string Root(std::string node) const;

private:
    std::map<std::string, std::string> parent_;
};

/// True for a display that a program writes to: a text display with an HD44780, or one with single
/// dots and an SSD1306 or SH1106.
[[nodiscard]] bool IsProgramDisplay(const Component& component);

/// Connects such a display to the microcontroller in the circuit that drives it, or says why that
/// is not possible. The microcontrollers have to be in the circuit already.
void AddProgramDisplay(Circuit& circuit, const Device& device, const Component& component);

} // namespace spark3d::electronics
