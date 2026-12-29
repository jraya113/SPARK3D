#pragma once

#include "spark3d/package/manifest.hpp"
#include "spark3d/package/package.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>

namespace spark3d::package {

/// Empty only when the memory is not enough.
[[nodiscard]] std::optional<PackedEntry> Pack(const Entry& entry);

/// The same, with the checksum for the manifest
[[nodiscard]] std::optional<PackedEntry> PackListed(const Entry& entry);

/// Puts a ZIP file together. It holds no date, so the same entries always give the same bytes.
class Writer {
public:
    /// Sizes and places from `longFrom` on are written in the ZIP64 form. Only tests need another number.
    explicit Writer(std::uint64_t longFrom = 0xffffffffU) : longFrom_(longFrom) {}

    /// False when the name is too long for a ZIP file.
    [[nodiscard]] bool Add(const PackedEntry& entry);
    [[nodiscard]] std::string Finish() &&;

private:
    std::uint64_t longFrom_;
    std::uint64_t count_ = 0;
    std::string out_;
    std::string directory_;
};

/// A SPARK3D file: the entries, and the manifest in front of them. `others` are the further documents, as in Manifest.
[[nodiscard]] std::optional<std::string> WriteContainer(Kind kind, std::span<const PackedEntry> entries,
                                                        const std::map<std::string, Kind, std::less<>>& others = {});
[[nodiscard]] std::optional<std::string> WriteContainer(Kind kind, std::span<const Entry> entries);

} // namespace spark3d::package
