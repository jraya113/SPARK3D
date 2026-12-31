#include "spark3d/package/manifest.hpp"

#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <stdexcept>
#include <utility>

namespace spark3d::package {

namespace {

using nlohmann::json;

constexpr const char* kFormat = "SPARK3D_CONTAINER";
constexpr std::array<std::string_view, 4> kKinds{"part", "assembly", "drawing", "presentation"}; // In the order of Kind

/// In the main document, or in presentations/<name>/
bool IsMedia(std::string_view name) {
    constexpr std::string_view kOthers = "presentations/";
    if (name.starts_with(kOthers)) {
        const auto end = name.find('/', kOthers.size());
        name = end == std::string_view::npos ? std::string_view() : name.substr(end + 1);
    }
    return name.starts_with(kMediaFolder);
}

/// What an entry is for, for people and other programs that look into the file
std::string_view RoleOf(std::string_view name) {
    if (name.starts_with("linked/") || name.find("/linked/") != std::string_view::npos) {
        return "linked_part";
    }
    const auto slash = name.rfind('/');
    const std::string_view file = slash == std::string_view::npos ? name : name.substr(slash + 1);
    if (file == kDocumentEntry) {
        return "parametric_history";
    }
    if (file == kDrawingEntry) {
        return "drawing";
    }
    if (file == kPresentationEntry) {
        return "presentation";
    }
    if (file == kReleasedEntry) {
        return "released_revision";
    }
    if (IsMedia(name)) {
        return "media";
    }
    if (name.ends_with(kShapesEntry)) {
        return "topology_map";
    }
    return name.ends_with(".brep") ? "brep_cache" : "other";
}

Kind KindFrom(const json& name) {
    const auto kind = std::ranges::find(kKinds, name.get<std::string>());
    if (kind == kKinds.end()) {
        throw std::runtime_error("unknown kind of document");
    }
    return static_cast<Kind>(kind - kKinds.begin());
}

bool IsSha256(std::string_view text) {
    return text.size() == 64 && std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

} // namespace

std::string_view NameOf(Kind kind) {
    return kKinds.at(static_cast<std::size_t>(kind));
}

std::optional<Kind> Manifest::KindOf(std::string_view folder) const {
    if (folder.empty()) {
        return kind;
    }
    const auto it = others.find(folder);
    return it == others.end() ? std::nullopt : std::optional(it->second);
}

const ManifestItem* Manifest::Find(std::string_view name) const {
    const auto it = entries.find(name);
    return it == entries.end() ? nullptr : &it->second;
}

std::string ToText(const Manifest& manifest) {
    json entries = json::object();
    for (const auto& [name, item] : manifest.entries) {
        json entry{{"sha256", item.sha256}, {"bytes", item.bytes}, {"role", RoleOf(name)}};
        if (item.schemaVersion > 0) {
            entry["schema_version"] = item.schemaVersion;
        }
        entries[name] = std::move(entry);
    }
    json j{{"format", kFormat},
           {"container_version", manifest.version},
           {"kind", NameOf(manifest.kind)},
           {"producer", {{"name", "SPARK3D"}}},
           {"entries", std::move(entries)}};
    for (const auto& [folder, kind] : manifest.others) {
        j["documents"][folder] = {{"kind", NameOf(kind)}};
    }
    return j.dump(1);
}

std::optional<Manifest> ParseManifest(std::string_view text) {
    if (IsTooDeep(text)) {
        return std::nullopt;
    }
    try {
        const json j = json::parse(text);
        if (j.at("format") != kFormat) {
            return std::nullopt;
        }
        Manifest out;
        out.version = WholeNumber(j.at("container_version"));
        if (out.version > kContainerVersion) {
            return out;
        }
        if (out.version < 1) {
            return std::nullopt;
        }
        out.kind = KindFrom(j.at("kind"));
        const json documents = j.value("documents", json::object());
        for (const auto& [folder, document] : documents.items()) {
            out.others.emplace(folder, KindFrom(document.at("kind")));
        }
        for (const auto& [name, entry] : j.at("entries").items()) {
            ManifestItem item{entry.at("sha256").get<std::string>(), WholeNumber<std::uint64_t>(entry.at("bytes")),
                              WholeNumber(entry, "schema_version", 0)};
            if (!IsSha256(item.sha256)) {
                return std::nullopt;
            }
            out.entries.emplace(name, std::move(item));
        }
        return out;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace spark3d::package
