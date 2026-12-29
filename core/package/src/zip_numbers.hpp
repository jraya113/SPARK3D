#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The whole numbers in a ZIP file, which have their lowest byte first.
namespace spark3d::package {

inline void Put(std::string& out, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out += i < 4 ? static_cast<char>((value >> (8 * i)) & 0xffU) : '\0';
    }
}

[[nodiscard]] inline std::uint32_t Get(std::string_view bytes, std::size_t at, int count) {
    std::uint32_t value = 0;
    for (int i = 0; i < count; ++i) {
        value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(i)])) << (8 * i);
    }
    return value;
}

[[nodiscard]] inline std::uint64_t GetLong(std::string_view bytes, std::size_t at) {
    return Get(bytes, at, 4) | static_cast<std::uint64_t>(Get(bytes, at + 4, 4)) << 32U;
}

} // namespace spark3d::package
