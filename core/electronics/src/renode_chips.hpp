#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// A family of ARM or RISC-V chips that Renode simulates, and where SPARK3D finds the parts of it
/// that touch the circuit.
struct RenodeChip {
    /// How the registers of a port tell what its pins do.
    enum class Ports { Stm32, Stm32F1, Nrf52, SiFive };
    enum class Converter {
        None,
        Renode, // Renode has a model of it, which is given the voltages
        Own,    // SPARK3D answers for it: Renode's model takes no voltages, or there is none
    };

    std::string_view name;     // Such as "stm32f103"
    std::string_view platform; // The file in Renode's folder platforms/cpus, without its extension
    Ports ports = Ports::Stm32;
    std::uint32_t firstPort = 0; // Address of the registers of port A or 0
    std::uint32_t portDistance = 0;
    int portCount = 0;
    double hertz = 0.0; // Usual clock
    double mostHertz = 0.0;
    double mostTimerHertz = 0.0; // The slower half of the timers of an STM32 is limited to this. 0: no limit
    Converter converter = Converter::None;
    std::uint32_t converterAddress = 0;
    std::string_view serial;   // Names of the serial ports in Renode, with spaces between them
    std::uint32_t program = 0; // Where the memory for programs begins
    std::uint32_t programSize = 0;
    double pinAmps = 0.025; // What a pin can stand
};

/// The family of a chip or of a small board with one, from the text beside it in the circuit.
[[nodiscard]] const RenodeChip* FindRenodeChip(std::string_view text);
/// The family with exactly this name.
[[nodiscard]] const RenodeChip* RenodeChipNamed(std::string_view name);

/// The input of the analog converter that shares a pin, or -1.
[[nodiscard]] int AnalogChannel(const RenodeChip& chip, char port, int bit);

/// The bytes of a program by their address. Neighbors are joined.
using ProgramImage = std::map<std::uint32_t, std::vector<unsigned char>>;

/// Reads a program in the Intel HEX format, whose addresses can be anywhere in 32 bits.
[[nodiscard]] kernel::Result<ProgramImage> ReadProgramImage(std::string_view hex);

/// The program in a file of the ELF format, for chips with 32 bits and for AVR chips.
[[nodiscard]] kernel::Result<std::string> HexFromElf(std::string_view elf);

/// What Renode needs to know to start a program.
struct ProgramStart {
    std::uint32_t vectors = 0; // Of an ARM chip: the table that holds the two below
    std::uint32_t stack = 0;
    std::uint32_t entry = 0;
};
/// Fails when the program does not belong into the chip.
[[nodiscard]] kernel::Result<ProgramStart> FindStart(const RenodeChip& chip, const ProgramImage& program);

/// The description of the chip for Renode. It is Renode's own one without the parts that would be
/// fetched from the internet.
[[nodiscard]] std::string PlatformWithoutDownloads(std::string_view platform);
/// What SPARK3D adds to it: the clock, and the converter when it answers for that itself.
[[nodiscard]] std::string PlatformAdditions(const RenodeChip& chip, double hertz, std::string_view platform);

/// The commands that start a chip. The files are in the folder of the script: chip.repl,
/// additions.repl and program.hex. The text of serial port i goes to serial<i>.txt.
[[nodiscard]] std::string StartScript(const RenodeChip& chip, const ProgramStart& start, double hertz, std::string_view folder);
/// The commands that start its program again.
[[nodiscard]] std::string RestartScript(const RenodeChip& chip, const ProgramStart& start);

} // namespace spark3d::electronics
