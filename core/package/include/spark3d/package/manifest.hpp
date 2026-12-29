#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

// The list of what is in a SPARK3D file, with a checksum of every entry.
namespace spark3d::package {

inline constexpr std::string_view kManifestEntry = "manifest.json";

/// Raise it when an older program could misread how the file is put together. The entries have versions of their own.
inline constexpr int kContainerVersion = 1;

/// What the main document of a file is
enum class Kind { Part, Assembly, Drawing, Presentation };

[[nodiscard]] std::string_view NameOf(Kind kind);

struct ManifestItem {
    std::string sha256;
    std::uint64_t bytes = 0;
    int schemaVersion = 0; // 0 for an entry that has none
};

struct Manifest {
    int version = kContainerVersion;
    Kind kind = Kind::Part;
    std::map<std::string, Kind, std::less<>> others; // Further documents, by their folder such as "parts/Shaft"
    std::map<std::string, ManifestItem, std::less<>> entries;

    /// Of the document in this folder, or of the main one when it is empty
    [[nodiscard]] std::optional<Kind> KindOf(std::string_view folder) const;
    [[nodiscard]] const ManifestItem* Find(std::string_view name) const;
};

[[nodiscard]] std::string ToText(const Manifest& manifest);

/// Empty when the text is damaged or belongs to another program. The entries of a newer version are left out.
[[nodiscard]] std::optional<Manifest> ParseManifest(std::string_view text);

} // namespace spark3d::package
