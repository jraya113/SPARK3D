#include "renode_chips.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iterator>
#include <system_error>

namespace spark3d::electronics {

namespace {

using Ports = RenodeChip::Ports;
using Converter = RenodeChip::Converter;

constexpr std::uint32_t kStm32Flash = 0x08000000;

constexpr auto kFamilies = std::to_array<RenodeChip>({
    {"stm32f0", "stm32f0", Ports::Stm32, 0x48000000, 0x400, 6, 48e6, 48e6, 0.0, Converter::Renode, 0, "usart1 usart2 usart3 usart4 usart5 usart6",
     kStm32Flash, 0x40000},
    {"stm32f1", "stm32f103", Ports::Stm32F1, 0x40010800, 0x400, 7, 72e6, 72e6, 0.0, Converter::Own, 0x40012400, "usart1 usart2 usart3",
     kStm32Flash, 0x100000},
    {"stm32f4", "stm32f4", Ports::Stm32, 0x40020000, 0x400, 9, 84e6, 180e6, 100e6, Converter::Own, 0x40012000, "usart1 usart2 usart3 uart4 uart5",
     kStm32Flash, 0x200000},
    {"stm32f7", "stm32f746", Ports::Stm32, 0x40020000, 0x400, 9, 216e6, 216e6, 108e6, Converter::Own, 0x40012000, "usart1 usart2 usart3 usart6",
     kStm32Flash, 0x200000},
    {"stm32g0", "stm32g0", Ports::Stm32, 0x50000000, 0x400, 6, 64e6, 64e6, 0.0, Converter::Renode, 0, "usart1 usart2 usart3 usart4 usart5 usart6",
     kStm32Flash, 0x80000, 0.015},
    {"nrf52840", "nrf52840", Ports::Nrf52, 0x50000000, 0x300, 2, 64e6, 64e6, 0.0, Converter::None, 0, "uart0 uart1", 0, 0x100000, 0.015},
    {"fe310", "sifive-fe310", Ports::SiFive, 0x10012000, 0, 1, 16e6, 320e6, 0.0, Converter::None, 0, "uart0 uart1", 0x20000000, 0x20000000, 0.02},
});

/// Small boards that are named after their color or maker instead of their chip.
struct Board {
    std::string_view name;
    std::string_view family;
};
constexpr auto kBoards = std::to_array<Board>({
    {"bluepill", "stm32f1"}, {"blue pill", "stm32f1"}, {"blue_pill", "stm32f1"}, {"blackpill", "stm32f4"}, {"black pill", "stm32f4"},
    {"black_pill", "stm32f4"}, {"maple mini", "stm32f1"}, {"maple_mini", "stm32f1"},
});

std::string Hex(std::uint32_t value) {
    std::array<char, 8> digits{};
    const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), value, 16).ptr;
    return "0x" + std::string(digits.data(), end);
}

std::string Hertz(double value) {
    return std::to_string(std::llround(value));
}

std::uint32_t WordAt(const ProgramImage& program, std::uint32_t address) {
    std::uint32_t out = 0;
    for (const auto& [start, bytes] : program) {
        for (std::uint32_t i = 0; i < 4; ++i) {
            const std::uint32_t at = address + i - start;
            if (address + i >= start && at < bytes.size()) {
                out |= static_cast<std::uint32_t>(bytes[at]) << (8 * i);
            }
        }
    }
    return out;
}

/// Calls `each` with every line, without its end.
void ForEachLine(std::string_view text, const auto& each) {
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        auto line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.remove_suffix(1);
        }
        each(line);
    }
}

/// The clock settings of a chip, where Renode has none or does not keep what a program writes. The
/// program would wait forever or find a wrong frequency. Each clock is ready once it is switched on:
/// `ready` changes `value`, which the program writes at request.Offset, in the language Python.
std::string OwnClocks(std::string_view atStart, std::string_view ready) {
    return "spark3dClocks: Python.PythonPeripheral @ sysbus 0x40021000\n    size: 0x400\n    initable: true\n    script: '''\n"
           "if request.IsInit:\n    kept = " + std::string(atStart) + "\nelif request.IsWrite:\n    value = request.Value\n" + std::string(ready) +
           "    kept[request.Offset] = value\nelif request.IsRead:\n    request.Value = kept.get(request.Offset, 0)\n'''\n\n";
}

} // namespace

const RenodeChip* RenodeChipNamed(std::string_view name) {
    const auto it = std::ranges::find(kFamilies, name, &RenodeChip::name);
    return it != kFamilies.end() ? &*it : nullptr;
}

const RenodeChip* FindRenodeChip(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    for (const auto& family : kFamilies) {
        if (lower.find(family.name) != std::string::npos) {
            return &family;
        }
    }
    for (const auto& board : kBoards) {
        if (lower.find(board.name) != std::string::npos) {
            return RenodeChipNamed(board.family);
        }
    }
    return nullptr;
}

int AnalogChannel(const RenodeChip& chip, char port, int bit) {
    if (chip.converter == Converter::None) {
        return -1;
    }
    if (port == 'A' && bit < 8) {
        return bit;
    }
    if (chip.name == "stm32g0") {
        switch (port == 'B' ? bit : -1) {
            case 0: return 8;
            case 1: return 9;
            case 2: return 10;
            case 10: return 11;
            case 11: return 15;
            case 12: return 16;
            default: return -1;
        }
    }
    return port == 'B' && bit < 2 ? bit + 8 : port == 'C' && bit < 6 ? bit + 10 : -1;
}

kernel::Result<ProgramImage> ReadProgramImage(std::string_view hex) {
    using Res = kernel::Result<ProgramImage>;
    constexpr std::size_t kMostBytes = std::size_t{1} << 23;
    ProgramImage out;
    std::uint32_t base = 0;
    std::size_t total = 0;
    bool isDamaged = false;
    bool hasEnded = false;
    ForEachLine(hex, [&](std::string_view line) {
        if (line.empty() || hasEnded || isDamaged) {
            return;
        }
        if (line.front() != ':' || line.size() < 11 || line.size() % 2 == 0) {
            isDamaged = true;
            return;
        }
        std::vector<unsigned char> bytes;
        unsigned sum = 0;
        for (std::size_t i = 1; i < line.size(); i += 2) {
            unsigned value = 0;
            const auto [next, error] = std::from_chars(line.data() + i, line.data() + i + 2, value, 16);
            isDamaged = isDamaged || error != std::errc() || next != line.data() + i + 2;
            bytes.push_back(static_cast<unsigned char>(value));
            sum += value;
        }
        const std::size_t count = bytes[0];
        if (isDamaged || sum % 256 != 0 || bytes.size() != count + 5) {
            isDamaged = true;
            return;
        }
        if (bytes[3] == 1) {
            hasEnded = true;
        } else if (bytes[3] == 2 || bytes[3] == 4) {
            isDamaged = count != 2;
            if (!isDamaged) {
                base = (bytes[4] * 256U + bytes[5]) * (bytes[3] == 2 ? 16U : 65536U);
            }
        } else if (bytes[3] == 0) {
            const std::uint32_t address = base + bytes[1] * 256U + bytes[2];
            total += count;
            auto before = out.upper_bound(address);
            const bool joins = before != out.begin() && std::prev(before)->first + std::prev(before)->second.size() == address;
            auto& block = joins ? std::prev(before)->second : out[address];
            block.insert(block.end(), bytes.begin() + 4, bytes.end() - 1);
        }
        isDamaged = isDamaged || total > kMostBytes;
    });
    return hasEnded && !isDamaged && total > 0 ? Res::Success(std::move(out)) : Res::Failure("This is not a complete program file");
}

kernel::Result<std::string> HexFromElf(std::string_view elf) {
    using Res = kernel::Result<std::string>;
    const auto damaged = [] { return Res::Failure("This is not a complete program file for a microcontroller"); };
    const auto number = [elf](std::size_t at, std::size_t bytes) {
        std::uint32_t out = 0;
        for (std::size_t i = 0; i < bytes && at + i < elf.size(); ++i) {
            out |= static_cast<std::uint32_t>(static_cast<unsigned char>(elf[at + i])) << (8 * i);
        }
        return out;
    };
    constexpr std::uint32_t kAvr = 83;
    // 32 bits, with the low byte of each number first
    if (elf.size() < 52 || elf[4] != 1 || elf[5] != 1) {
        return damaged();
    }
    std::string out;
    const auto record = [&out](unsigned address, unsigned type, std::string_view data) {
        constexpr std::string_view kDigits = "0123456789ABCDEF";
        unsigned sum = 0;
        const auto add = [&](unsigned byte) {
            out += kDigits[byte / 16];
            out += kDigits[byte % 16];
            sum += byte;
        };
        out += ':';
        add(static_cast<unsigned>(data.size()));
        add(address / 256);
        add(address % 256);
        add(type);
        for (const char c : data) {
            add(static_cast<unsigned char>(c));
        }
        add((256 - sum % 256) % 256);
        out += '\n';
    };
    const std::size_t table = number(28, 4);
    const std::size_t size = number(42, 2);
    const std::size_t count = number(44, 2);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = table + i * size;
        const std::size_t from = number(at + 4, 4);
        const std::uint32_t address = number(at + 12, 4); // Where it lies in the chip, not where the program copies it
        const std::size_t length = number(at + 16, 4);
        if (size < 32 || at + size > elf.size() || from + length > elf.size()) {
            return damaged();
        }
        // An AVR file also holds settings and stored values, at addresses that the chip does not have.
        if (number(at, 4) != 1 || length == 0 || (number(18, 2) == kAvr && address >= 0x800000)) {
            continue;
        }
        std::uint32_t high = ~0U;
        for (std::size_t done = 0; done < length;) {
            const auto now = address + static_cast<std::uint32_t>(done);
            if (now >> 16 != high) {
                high = now >> 16;
                const char bytes[] = {static_cast<char>(high >> 8), static_cast<char>(high & 0xFF)};
                record(0, 4, {bytes, 2});
            }
            const std::size_t step = std::min<std::size_t>({16, length - done, 0x10000 - (now & 0xFFFF)});
            record(now & 0xFFFF, 0, elf.substr(from + done, step));
            done += step;
        }
    }
    if (out.empty()) {
        return damaged();
    }
    record(0, 1, {});
    return Res::Success(std::move(out));
}

kernel::Result<ProgramStart> FindStart(const RenodeChip& chip, const ProgramImage& program) {
    using Res = kernel::Result<ProgramStart>;
    const auto isInside = [&chip](std::uint32_t address) { return address >= chip.program && address - chip.program < chip.programSize; };
    // A file can also hold settings of the chip, which lie outside the memory for programs.
    const auto first = std::ranges::find_if(program, [&](const auto& block) { return isInside(block.first); });
    const std::string other = "The program is for another chip: it does not begin in the program memory of the " + std::string(chip.name);
    if (first == program.end()) {
        return Res::Failure(other);
    }
    ProgramStart out;
    out.vectors = first->first;
    out.entry = first->first;
    if (chip.ports != Ports::SiFive) {
        out.stack = WordAt(program, out.vectors);
        out.entry = WordAt(program, out.vectors + 4);
        const bool isInMemory = out.stack >= 0x10000000 && out.stack <= 0x20100000;
        if (!isInMemory || !isInside(out.entry & ~1U) || (out.entry & 1U) == 0) {
            return Res::Failure(other);
        }
    }
    return Res::Success(out);
}

std::string PlatformWithoutDownloads(std::string_view platform) {
    std::string out;
    ForEachLine(platform, [&out](std::string_view line) {
        const auto at = line.find("ApplySVD");
        // The block that holds the line may not become empty.
        out += at == std::string_view::npos ? std::string(line) : std::string(line.substr(0, at)) + "Tag <0xF0000000, 0xF0000003> \"NONE\"";
        out += '\n';
    });
    return out;
}

std::string PlatformAdditions(const RenodeChip& chip, double hertz, std::string_view platform) {
    std::string out = "using \"./chip.repl\"\n\n"; // Only then may it change what is there
    if (chip.ports != Ports::SiFive) {
        out += "nvic:\n    systickFrequency: " + Hertz(hertz) + "\n\n";
    }
    if (chip.ports == Ports::Stm32 || chip.ports == Ports::Stm32F1) {
        ForEachLine(platform, [&](std::string_view line) {
            const auto name = line.substr(0, std::min(line.find(':'), line.size()));
            if (!line.starts_with("timer") || line.find("Timers.STM32_Timer") == std::string_view::npos) {
                return;
            }
            // Timers 2 to 7 and 12 to 14 are on the slower of the two buses.
            const auto number = name.substr(5);
            const bool isSlow = number.size() == 1 ? number >= "2" && number <= "7" : number >= "12" && number <= "14";
            const double halved = chip.mostTimerHertz > 0.0 && isSlow && hertz > chip.mostTimerHertz ? hertz / 2.0 : hertz;
            out += std::string(name) + ":\n    frequency: " + Hertz(halved) + "\n\n";
        });
    }
    if (chip.converter == Converter::Own) {
        out += "spark3dConverter: Bus.ExternalControlBusPeripheral @ sysbus " + Hex(chip.converterAddress) + "\n    size: 0x400\n\n";
    }
    const bool isF0 = chip.name == "stm32f0";
    if (chip.ports == Ports::Stm32F1 || isF0) {
        out += isF0 ? "rcc: @ none\n\n" : "";
        out += OwnClocks("{0x00: 0x83, 0x14: 0x14, 0x24: 0x0C000000}", R"(    if request.Offset == 0x00:
        value = (value & ~0x02020002) | ((value & 0x01010001) << 1)
    elif request.Offset == 0x04:
        value = (value & ~0xC) | ((value & 3) << 2)
    elif request.Offset in (0x20, 0x24):
        value = (value & ~2) | ((value & 1) << 1)
    elif request.Offset == 0x34:
        value = (value & ~0x20002) | ((value & 0x10001) << 1)
)");
        out += "spark3dFlashSettings: Memory.MappedMemory @ sysbus 0x40022000\n    size: 0x400\n\n";
    }
    if (chip.ports == Ports::Stm32F1) {
        out += "spark3dBits: Miscellaneous.BitBanding @ sysbus <0x42000000, +0x2000000>\n    peripheralBase: 0x40000000\n\n";
    }
    if (chip.name == "stm32g0") {
        // Renode's own part for the interrupts of the pins is that of another family.
        out += "rcc: @ none\n\n";
        out += OwnClocks("{0x00: 0x500, 0x0C: 0x1000}", R"(    if request.Offset == 0x00:
        value = (value & ~0x02020400) | ((value & 0x01010000) << 1) | ((value & 0x100) << 2)
    elif request.Offset == 0x08:
        value = (value & ~0x38) | ((value & 7) << 3)
    elif request.Offset in (0x5C, 0x60):
        value = (value & ~2) | ((value & 1) << 1)
)");
        out += R"(exti: @ sysbus 0xA0010000

spark3dPinInterrupts: IRQControllers.STM32WBA_EXTI @ sysbus <0x40021800, +0x400>
    numberOfOutputLines: 16
    [0, 1] -> nvicInput5@[0, 1]
    [2, 3] -> nvicInput6@[0, 1]
    [4-15] -> nvicInput7@[0-11]

)";
        for (int port = 0; port < chip.portCount; ++port) {
            out += std::string("gpioPort") + static_cast<char>('A' + port) + ":\n    [0-15] -> spark3dPinInterrupts#" + std::to_string(port) +
                   "@[0-15]\n\n";
        }
    }
    if (chip.ports == Ports::SiFive) {
        out += "clint:\n    frequency: 32768\n\n"; // As on the boards, whose crystal gives it
    }
    // Some descriptions are for a family whose members have memories of different sizes.
    if (chip.ports == Ports::Stm32 && platform.find("sysbus 0x08000000") == std::string_view::npos) {
        out += "spark3dProgram: Memory.MappedMemory @ sysbus 0x08000000\n    size: " + Hex(chip.programSize) + "\n\n";
    }
    if (chip.ports == Ports::Stm32 && platform.find("sysbus 0x20000000") == std::string_view::npos) {
        out += "spark3dMemory: Memory.MappedMemory @ sysbus 0x20000000\n    size: 0x40000\n\n";
    }
    if (chip.ports == Ports::Stm32F1 || chip.ports == Ports::SiFive || chip.name == "stm32g0") {
        out += "spark3dPorts: Memory.MappedMemory @ sysbus 0xA0000000\n    size: 0x1000\n\n";
    }
    return out;
}

std::string RestartScript(const RenodeChip& chip, const ProgramStart& start) {
    std::string out = "mach set 0\nmachine Reset\n";
    if (chip.ports != Ports::SiFive) {
        out += "cpu VectorTableOffset " + Hex(start.vectors) + "\ncpu SP " + Hex(start.stack) + "\n";
    }
    return out + "cpu PC " + Hex(start.entry) + "\n";
}

std::string StartScript(const RenodeChip& chip, const ProgramStart& start, double hertz, std::string_view folder) {
    std::string place;
    for (const char c : folder) {
        place += c == ' ' ? "\\ " : std::string(1, c);
    }
    const auto file = [&place](const std::string& name) { return "@" + place + "/" + name; };
    std::string out = "logLevel 3\nmach create \"chip\"\n";
    out += "machine LoadPlatformDescription " + file("additions.repl") + "\n";
    out += "cpu PerformanceInMips " + std::to_string(std::max(1LL, std::llround(hertz / 1e6))) + "\n";
    out += "sysbus LoadHEX " + file("program.hex") + "\n";
    if (chip.ports == Ports::Stm32F1) {
        // Renode forgets what a program writes to the pins that are inputs, but that chooses
        // between their pull-up and their pull-down. So the writes are kept in a memory.
        for (int port = 0; port < chip.portCount; ++port) {
            const auto keep = Hex(0xA0000000U + 4U * static_cast<std::uint32_t>(port));
            const auto address = chip.firstPort + chip.portDistance * static_cast<std::uint32_t>(port);
            const auto hook = [&](std::uint32_t offset, const std::string& change) {
                out += "sysbus AddWatchpointHook " + Hex(address + offset) + " DoubleWord Write \"\"\"\nk = self.ReadDoubleWord(" + keep +
                       ")\nself.WriteDoubleWord(" + keep + ", " + change + ")\n\"\"\"\n";
            };
            hook(0x0C, "value & 0xFFFF");
            hook(0x10, "((k & ~(value >> 16)) | value) & 0xFFFF");
            hook(0x14, "k & ~value & 0xFFFF");
        }
    }
    if (chip.ports == Ports::SiFive) {
        // Renode ignores the pull-ups and gives 0 to a program that reads them. A program that adds
        // one to the others therefore writes only that one.
        out += "sysbus AddWatchpointHook " + Hex(chip.firstPort + 0x10) + " DoubleWord Write \"\"\"\nk = self.ReadDoubleWord(0xA0000000)\n" +
               "self.WriteDoubleWord(0xA0000000, (k | value) if value else 0)\n\"\"\"\n";
    }
    if (chip.name == "stm32g0") {
        // The channels to convert can be given as a list of up to 8 numbers. Renode only knows the other
        // way, with one bit for each channel, so the list is changed into that before each start.
        out += "sysbus AddWatchpointHook 0x40012428 DoubleWord Write \"\"\"\nself.WriteDoubleWord(0xA0000000, value)\n\"\"\"\n";
        out += R"(sysbus AddWatchpointHook 0x40012408 DoubleWord Write """
if value & 4 and self.ReadDoubleWord(0x4001240C) & 0x200000:
    k = self.ReadDoubleWord(0xA0000000)
    m = 0
    for i in range(8):
        n = (k >> (4 * i)) & 15
        if n == 15:
            break
        m |= 1 << n
    self.WriteDoubleWord(0x40012428, m)
"""
)";
    }
    int number = 0;
    for (std::string_view names = chip.serial; !names.empty();) {
        const auto end = std::min(names.find(' '), names.size());
        out += std::string(names.substr(0, end)) + " CreateFileBackend " + file("serial" + std::to_string(number++) + ".txt") + " true\n";
        names.remove_prefix(std::min(end + 1, names.size()));
    }
    return out + RestartScript(chip, start);
}

} // namespace spark3d::electronics
