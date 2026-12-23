#include "pico_chip.hpp"

#include "intel_hex.hpp"

#include <algorithm>
#include <cstdint>
#include <regex>

namespace spark3d::electronics {

namespace {

constexpr std::uint32_t kFlash = 0x10000000;
constexpr std::size_t kMostFlash = std::size_t{16} << 20;
constexpr const char* kOtherChip = "The program is for another chip, not for an RP2040. Programs of a Pico 2 do not run on a Pico";

std::string Lower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return out;
}

/// The check value that the chip itself tests before it starts a program: over the first 252 bytes.
std::uint32_t StartCheck(const std::vector<unsigned char>& flash) {
    std::uint32_t out = 0xFFFFFFFF;
    for (std::size_t i = 0; i < 252; ++i) {
        out ^= static_cast<std::uint32_t>(flash[i]) << 24;
        for (int bit = 0; bit < 8; ++bit) {
            out = (out << 1) ^ ((out >> 31) != 0 ? 0x04C11DB7U : 0U);
        }
    }
    return out;
}

} // namespace

bool HasWireless(std::string_view value) {
    static const std::regex wireless("pico[ _-]?wh?($|[^a-z])");
    return std::regex_search(Lower(value), wireless);
}

bool IsPico(std::string_view text) {
    const std::string lower = Lower(text);
    // Boards that count their pins in another way, and the Pico 2
    static const std::regex other("esp32|arduino|xiao|feather|qt ?py|itsybitsy|pro ?micro|rp235|pico[ _-]?2");
    static const std::regex pico("rp2040|(^|[^a-z])pico(w|h|wh)?($|[^a-z0-9])");
    return std::regex_search(lower, pico) && !std::regex_search(lower, other);
}

kernel::Result<std::string> HexFromUf2(std::string_view uf2) {
    using Res = kernel::Result<std::string>;
    constexpr std::size_t kBlock = 512;
    constexpr std::uint32_t kFamily = 0xE48BFF56; // RP2040
    IntelHex out;
    bool isOther = false;
    if (uf2.empty() || uf2.size() % kBlock != 0) {
        return Res::Failure("This is not a complete program file in the .uf2 format");
    }
    for (std::size_t at = 0; at < uf2.size(); at += kBlock) {
        const auto number = [block = uf2.substr(at, kBlock)](std::size_t place) {
            std::uint32_t value = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                value |= static_cast<std::uint32_t>(static_cast<unsigned char>(block[place + i])) << (8 * i);
            }
            return value;
        };
        const auto flags = number(8);
        const auto size = number(16);
        if (number(0) != 0x0A324655 || number(4) != 0x9E5D5157 || number(508) != 0x0AB16F30 || size > 476) {
            return Res::Failure("This is not a complete program file in the .uf2 format");
        }
        if ((flags & 0x2000U) != 0 && number(28) != kFamily) {
            isOther = true;
        } else if ((flags & 1U) == 0) { // Otherwise it is not for the flash memory.
            out.Add(number(12), uf2.substr(at + 32, size));
        }
    }
    return out.IsEmpty() ? Res::Failure(isOther ? kOtherChip : "This file holds no program") : Res::Success(out.Finish());
}

kernel::Result<std::vector<unsigned char>> PicoFlash(const ProgramImage& program) {
    using Res = kernel::Result<std::vector<unsigned char>>;
    std::vector<unsigned char> out;
    for (const auto& [address, bytes] : program) {
        if (address < kFlash || address - kFlash + bytes.size() > kMostFlash) {
            continue;
        }
        const std::size_t at = address - kFlash;
        out.resize(std::max(out.size(), at + bytes.size()), 0xFF);
        std::ranges::copy(bytes, out.begin() + static_cast<std::ptrdiff_t>(at));
    }
    if (out.size() <= 256) {
        return Res::Failure(kOtherChip);
    }
    const std::uint32_t check = out[252] | static_cast<std::uint32_t>(out[253]) << 8 | static_cast<std::uint32_t>(out[254]) << 16 |
                                static_cast<std::uint32_t>(out[255]) << 24;
    return check == StartCheck(out) ? Res::Success(std::move(out)) : Res::Failure(kOtherChip);
}

} // namespace spark3d::electronics
