#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// How the entries of a ZIP file are packed and checked.
namespace spark3d::package {

/// Deflate cannot pack anything tighter, so a larger claim is a lie that would fill the memory.
constexpr std::size_t kBestRatio = 1032;

[[nodiscard]] std::uint32_t Crc(std::string_view data);

[[nodiscard]] std::optional<std::string> Deflate(std::string_view data);

/// Empty unless exactly `size` bytes come out.
[[nodiscard]] std::optional<std::string> Inflate(std::string_view packed, std::size_t size);

} // namespace spark3d::package
