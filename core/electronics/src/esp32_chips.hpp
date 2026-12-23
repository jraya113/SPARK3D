#pragma once

#include "renode_chips.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// A chip of the ESP32 family, which esp32sim simulates.
struct Esp32Chip {
    std::string_view name; // Such as "esp32c3"
    const char* title;     // Such as "ESP32-C3"
    unsigned number;       // Every program for the chip carries it.
    const char* rom;       // File with the fixed program that starts the chip
    std::size_t start;     // Where the start program is in the flash memory
    double hertz;          // Highest clock
    int pins;
    int bootPin;    // Low at the start: the chip waits for a new program instead.
    int serialSend; // Pins that carry the names of the serial port
    int serialReceive;
};

[[nodiscard]] const Esp32Chip* Esp32ChipNamed(std::string_view name);
/// The chip that a text beside a component names, of a module or of a board whose pins have the
/// numbers of the chip.
[[nodiscard]] const Esp32Chip* FindEsp32Chip(std::string_view text);
/// Whether the pin can measure a voltage.
[[nodiscard]] bool IsEsp32Analog(const Esp32Chip& chip, int pin);

/// The content of the flash memory, from its first byte. Fails when the program is for another chip.
[[nodiscard]] kernel::Result<std::vector<unsigned char>> Esp32Flash(const Esp32Chip& chip, const ProgramImage& program);

/// The whole flash memory as Intel HEX, from a .bin file: one with everything, or one with only the
/// program and beside it the two others that compilers make. `file` says where to look for those.
[[nodiscard]] kernel::Result<std::string> HexFromEsp32File(const Esp32Chip& chip, std::string_view content, const std::filesystem::path& file);

} // namespace spark3d::electronics
