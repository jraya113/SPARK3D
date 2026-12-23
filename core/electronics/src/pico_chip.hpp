#pragma once

#include "renode_chips.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// The chip of the Raspberry Pi Pico, which rp2040js simulates.
inline constexpr std::string_view kPicoChip = "rp2040";
inline constexpr double kPicoHertz = 125e6; // Usual clock. The program sets it.
inline constexpr double kPicoMostHertz = 420e6;
inline constexpr int kPicoPins = 30;
inline constexpr int kPicoLed = 25; // Of the board

/// Whether the text beside a component in the circuit names an RP2040 or a small board with it
/// whose pins have the numbers of the chip.
[[nodiscard]] bool IsPico(std::string_view text);

/// Whether the value names a Pico W, whose LED hangs on another chip.
[[nodiscard]] bool HasWireless(std::string_view value);

/// The program in a file of the UF2 format, as Intel HEX.
[[nodiscard]] kernel::Result<std::string> HexFromUf2(std::string_view uf2);

/// The content of the flash memory, from its first byte. Fails when the program is not for an RP2040.
[[nodiscard]] kernel::Result<std::vector<unsigned char>> PicoFlash(const ProgramImage& program);

} // namespace spark3d::electronics
