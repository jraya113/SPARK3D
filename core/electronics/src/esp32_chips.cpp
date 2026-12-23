#include "esp32_chips.hpp"

#include "intel_hex.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <regex>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

constexpr Esp32Chip kChips[] = {
    {"esp32", "ESP32", 0, "esp32_rev300_rom.elf", 0x1000, 240e6, 40, 0, 1, 3},
    {"esp32s3", "ESP32-S3", 9, "esp32s3_rev0_rom.elf", 0, 240e6, 49, 0, 43, 44},
    {"esp32c3", "ESP32-C3", 5, "esp32c3_rev3_rom.elf", 0, 160e6, 22, 9, 21, 20},
    {"esp32c6", "ESP32-C6", 13, "esp32c6_rev0_rom.elf", 0, 160e6, 31, 9, 16, 17},
};

constexpr std::size_t kPartitions = 0x8000; // Where the list of the parts of the flash memory is
constexpr unsigned char kImage = 0xE9;      // First byte of a program

std::size_t Number(std::string_view bytes, std::size_t at, std::size_t size) {
    std::size_t out = 0;
    for (std::size_t i = 0; i < size && at + i < bytes.size(); ++i) {
        out |= static_cast<std::size_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    }
    return out;
}

bool HasImage(std::string_view bytes, std::size_t at) {
    return at + 24 <= bytes.size() && static_cast<unsigned char>(bytes[at]) == kImage;
}

bool HasPartitions(std::string_view bytes, std::size_t at) {
    return Number(bytes, at, 2) == 0x50AA;
}

/// Why the program at this place is not for the chip, or nothing.
std::string WrongChip(const Esp32Chip& chip, std::string_view bytes, std::size_t at) {
    const auto number = Number(bytes, at + 12, 2);
    if (number == chip.number) {
        return {};
    }
    const auto* other = std::ranges::find(kChips, number, &Esp32Chip::number);
    return std::string("The program is for ") + (other == std::end(kChips) ? "another chip" : std::string("the ") + other->title) + ", not for the " + chip.title;
}

std::string ReadFile(const fs::path& file) {
    constexpr std::streamsize kMostBytes = 1 << 20;
    std::ifstream in(file, std::ios::binary);
    std::string out(static_cast<std::size_t>(kMostBytes), '\0');
    in.read(out.data(), kMostBytes);
    out.resize(static_cast<std::size_t>(in.gcount()));
    return out;
}

/// The first of these files that exists.
std::string ReadFirst(std::initializer_list<fs::path> files) {
    for (const auto& file : files) {
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) {
            return ReadFile(file);
        }
    }
    return {};
}

/// Where the list of parts puts the program that the chip starts first.
std::optional<std::size_t> ProgramPlace(std::string_view partitions) {
    std::optional<std::size_t> out;
    for (std::size_t at = 0; HasPartitions(partitions, at); at += 32) {
        const auto type = Number(partitions, at + 2, 1);
        const auto subtype = Number(partitions, at + 3, 1);
        if (type == 0 && subtype == 0) {
            return Number(partitions, at + 4, 4);
        }
        if (type == 0 && subtype == 0x10) {
            out = Number(partitions, at + 4, 4);
        }
    }
    return out;
}

/// Adds the bytes without the long stretches of 0xFF, which empty flash memory holds anyway.
void AddWithoutGaps(IntelHex& hex, std::size_t address, std::string_view bytes) {
    constexpr std::size_t kStretch = 256;
    for (std::size_t at = 0; at < bytes.size(); at += kStretch) {
        const auto part = bytes.substr(at, kStretch);
        hex.Add(static_cast<std::uint32_t>(address + at), part.substr(0, part.find_last_not_of('\xFF') + 1));
    }
}

} // namespace

const Esp32Chip* Esp32ChipNamed(std::string_view name) {
    const auto* it = std::ranges::find(kChips, name, &Esp32Chip::name);
    return it == std::end(kChips) ? nullptr : it;
}

const Esp32Chip* FindEsp32Chip(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    // Boards that count their pins in another way
    static const std::regex other("arduino|nano|xiao|feather|qt ?py|itsybitsy|d1[ _-]?mini");
    // "ESP32-S2" is another chip, but "ESP32-D0WD" and "ESP32-U4WDH" are the first one.
    static const std::regex pattern("esp32(?:[ _-]?([schp]\\d+))?");
    std::smatch m;
    if (std::regex_search(lower, other) || !std::regex_search(lower, m, pattern)) {
        return nullptr;
    }
    return Esp32ChipNamed("esp32" + m[1].str());
}

bool IsEsp32Analog(const Esp32Chip& chip, int pin) {
    if (chip.number == 0) {
        static constexpr int kPins[] = {0, 2, 4, 12, 13, 14, 15, 25, 26, 27};
        return (pin >= 32 && pin <= 39) || std::ranges::find(kPins, pin) != std::end(kPins);
    }
    return chip.number == 9 ? pin >= 1 && pin <= 20 : chip.number == 5 ? pin >= 0 && pin <= 5 : pin >= 0 && pin <= 6;
}

kernel::Result<std::vector<unsigned char>> Esp32Flash(const Esp32Chip& chip, const ProgramImage& program) {
    using Res = kernel::Result<std::vector<unsigned char>>;
    constexpr std::size_t kMegabyte = std::size_t{1} << 20;
    constexpr std::size_t kMostFlash = 16 * kMegabyte;
    std::string bytes;
    for (const auto& [address, part] : program) {
        if (address + part.size() > kMostFlash) {
            return Res::Failure("The program is too large for the chip");
        }
        bytes.resize(std::max(bytes.size(), address + part.size()), '\xFF');
        std::ranges::copy(part, bytes.begin() + static_cast<std::ptrdiff_t>(address));
    }
    if (!HasImage(bytes, chip.start)) {
        for (const auto& other : kChips) {
            if (HasImage(bytes, other.start)) {
                const auto wrong = WrongChip(chip, bytes, other.start);
                return Res::Failure(wrong.empty() ? "The program has no part that starts the chip" : wrong);
            }
        }
        return Res::Failure(std::string("This is not a complete program for the ") + chip.title);
    }
    if (const auto wrong = WrongChip(chip, bytes, chip.start); !wrong.empty()) {
        return Res::Failure(wrong);
    }
    // The program says for which size it was made, from 1 MB on.
    const auto size = kMegabyte << std::min<std::size_t>(Number(bytes, chip.start + 3, 1) >> 4, 4);
    std::size_t whole = std::max(size, 2 * kMegabyte);
    while (whole < bytes.size()) {
        whole *= 2;
    }
    bytes.resize(whole, '\xFF');
    return Res::Success({bytes.begin(), bytes.end()});
}

kernel::Result<std::string> HexFromEsp32File(const Esp32Chip& chip, std::string_view content, const fs::path& file) {
    using Res = kernel::Result<std::string>;
    IntelHex hex;
    for (const std::size_t start : {std::size_t{0}, std::size_t{0x1000}}) {
        if (HasImage(content, start) && HasPartitions(content, kPartitions)) {
            const auto wrong = WrongChip(chip, content, start);
            if (!wrong.empty()) {
                return Res::Failure(wrong);
            }
            AddWithoutGaps(hex, 0, content);
            return Res::Success(hex.Finish());
        }
    }
    if (!HasImage(content, 0)) {
        return Res::Failure(std::string("This is not a program for the ") + chip.title + ". Choose the .bin file that the compiler made");
    }
    if (const auto wrong = WrongChip(chip, content, 0); !wrong.empty()) {
        return Res::Failure(wrong);
    }
    // Only the program itself: "sketch.ino.bin" of the Arduino IDE, "firmware.bin" of PlatformIO, or that of ESP-IDF
    const auto beside = [&file](const char* end) {
        auto out = file;
        return out.replace_extension(end);
    };
    const auto folder = file.parent_path();
    const auto start = file.empty() ? std::string() : ReadFirst({beside(".bootloader.bin"), folder / "bootloader.bin", folder / "bootloader" / "bootloader.bin"});
    const auto partitions = file.empty() ? std::string() : ReadFirst({beside(".partitions.bin"), folder / "partitions.bin", folder / "partition_table" / "partition-table.bin"});
    const auto place = ProgramPlace(partitions);
    if (!HasImage(start, 0) || !place) {
        return Res::Failure("This file holds only a part of what the chip needs. Choose the file that ends with .merged.bin, "
                            "or keep the files bootloader.bin and partitions.bin beside this one");
    }
    if (*place <= kPartitions || start.size() > kPartitions - chip.start) {
        return Res::Failure("The files beside the program do not fit together");
    }
    AddWithoutGaps(hex, chip.start, start);
    AddWithoutGaps(hex, kPartitions, partitions);
    AddWithoutGaps(hex, *place, content);
    return Res::Success(hex.Finish());
}

} // namespace spark3d::electronics
