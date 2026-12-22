#pragma once

#include "component_models.hpp"

#include <string>

namespace spark3d::electronics {

/// True for a display that a program writes to: a text display with an HD44780, or one with single
/// dots and an SSD1306 or SH1106.
[[nodiscard]] bool IsProgramDisplay(const Component& component);

/// Connects such a display to the microcontroller in the circuit that drives it, or says why that
/// is not possible. The microcontrollers have to be in the circuit already.
void AddProgramDisplay(Circuit& circuit, const Device& device, const Component& component);

} // namespace spark3d::electronics
