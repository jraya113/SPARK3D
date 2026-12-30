#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The records of a ZIP file and the whole numbers in them, which have their lowest byte first.
namespace spark3d::package {

inline constexpr std::uint32_t kLocalHeader = 0x04034b50;
inline constexpr std::uint32_t kDirectoryHeader = 0x02014b50;
inline constexpr std::uint32_t kEndOfDirectory = 0x06054b50;
inline constexpr std::uint32_t kLongEnd = 0x06064b50;     // ZIP64, for files with long numbers
inline constexpr std::uint32_t kLongPointer = 0x07064b50; // ZIP64, says where kLongEnd is
inline constexpr std::size_t kLocalHeaderSize = 30;
inline constexpr std::size_t kDirectoryHeaderSize = 46;
inline constexpr std::size_t kEndOfDirectorySize = 22;
inline constexpr std::size_t kLongEndSize = 56;
inline constexpr std::size_t kLongPointerSize = 20;

/// In the ZIP64 form, which 3MF files use whatever their size, long numbers stand somewhere else and leave this behind.
inline constexpr std::uint32_t kElsewhere = 0xffffffffU;
inline constexpr std::uint32_t kCountElsewhere = 0xffffU;
/// The extra field of an entry that holds its long numbers
inline constexpr std::uint32_t kLongNumbersField = 1;

inline void Put(std::string& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out += i < 8 ? static_cast<char>((value >> static_cast<unsigned>(8 * i)) & 0xffU) : '\0';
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
