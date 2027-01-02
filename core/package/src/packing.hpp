#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// How the entries of a ZIP file are packed and checked.
namespace spark3d::package {

struct PackedEntry;

[[nodiscard]] std::uint32_t Crc(std::string_view data);

[[nodiscard]] std::optional<std::string> Deflate(std::string_view data);

/// Empty unless exactly `size` bytes come out.
[[nodiscard]] std::optional<std::string> Inflate(std::string_view packed, std::size_t size);

/// False when nothing real packs `size` bytes into so few. It is asked before any memory is set aside.
[[nodiscard]] bool IsPlausible(std::size_t packed, std::uint64_t size);

/// The content of an entry. Empty when it is damaged, claims more than can be packed in it, or holds a JSON text that is
/// too deep. Every reader of a file goes through this.
[[nodiscard]] std::optional<std::string> Unpack(const PackedEntry& entry);
/// The same without the bytes in the entry, for those that are still in the file.
[[nodiscard]] std::optional<std::string> Unpack(const PackedEntry& entry, std::string_view packed);

} // namespace spark3d::package
