#pragma once

#include "spark3d/electronics/device.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

// What helps to write a program for a programmable logic controller.
namespace spark3d::electronics {

/// A program in Structured Text to start from. It fits a controller with the usual terminals, see PlcTerminals.
struct PlcExample {
    const char* name;
    const char* about; // What it does, in a sentence
    std::string_view program;
};
/// The first one is an empty program.
[[nodiscard]] std::span<const PlcExample> PlcExamples();

/// A terminal of a controller that a program can use.
struct PlcTerminal {
    std::string name;  // On the housing, such as "I0.0"
    std::string place; // In the program, such as "%IX0.0"
    std::string type;  // Of a variable there, such as "BOOL"
};
/// The terminals of the controller `reference` in the device, in their order.
[[nodiscard]] std::vector<PlcTerminal> PlcTerminalsOf(const Device& device, std::string_view reference);

/// The mistake in a program and its line, counted from 1.
struct PlcMistake {
    std::string text;
    int line = 0; // 0 when it is not known
};
/// Checks a program for a controller. The text is empty when it can run.
[[nodiscard]] PlcMistake FindPlcMistake(std::string_view program);
/// The places in a program that the controller has no terminal for, such as "%QX2.1". Empty for a program with a mistake.
[[nodiscard]] std::vector<std::string> MissingPlcPlaces(std::string_view program, const std::vector<PlcTerminal>& terminals);

} // namespace spark3d::electronics
