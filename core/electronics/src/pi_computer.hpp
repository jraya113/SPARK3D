#pragma once

#include "spark3d/electronics/circuit.hpp"

#include <map>
#include <string>
#include <string_view>

namespace spark3d::electronics {

/// A Raspberry Pi with a 40-pin connector: the whole computer, not a Pico.
inline constexpr std::string_view kPiComputer = "raspberrypi";
inline constexpr double kPiHertz = 1.5e9; // Not simulated
inline constexpr int kPiPins = 28;

/// Whether the text beside a component names a Raspberry Pi or the connector of one.
[[nodiscard]] bool IsPiComputer(std::string_view text);

/// The number with which the model tells programs what it is. Without a known model that of a Pi 4.
[[nodiscard]] unsigned PiRevision(std::string_view text);

/// The component with the names of the pins of a Raspberry Pi, when it is drawn as a plain connector
/// that only numbers them.
[[nodiscard]] Component WithPiNames(Component component);

/// Says what is wrong with the text of a program, or nothing.
[[nodiscard]] std::string CheckPiProgram(std::string_view text);

/// Whether this is a converter of analog values that a Raspberry Pi can read.
[[nodiscard]] bool IsProgramConverter(const Component& component);

/// Adds such a converter. The controllers have to be in the circuit already.
void AddProgramConverter(Circuit& circuit, const Device& device, const Component& component, int number);

} // namespace spark3d::electronics
