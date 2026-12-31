#include "part_counts.hpp"

#include "spark3d/services/pdm/workspace.hpp"

#include <QTemporaryDir>

#include <nlohmann/json.hpp>

#include <set>

namespace spark3d::services::pdm {

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

fs::path FromUtf8(const std::string& text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string TextOf(const json& feature, const char* name) {
    const auto found = feature.find(name);
    return found != feature.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool Is(const json& feature, const char* name) {
    const auto found = feature.find(name);
    return found != feature.end() && found->is_boolean() && found->get<bool>();
}

} // namespace

std::map<std::string, int> CountParts(const json& document) {
    std::map<std::string, int> counts;
    const auto features = document.find("features");
    if (features == document.end() || !features->is_array()) {
        return counts;
    }
    std::map<std::string, std::string> partOf; // By body, also those that patterns make
    std::set<std::string> notLoaded;           // Components that belong to the assembly although they are suppressed
    for (const auto& feature : *features) {
        if (!feature.is_object() || Is(feature, "rolledBack")) {
            continue;
        }
        const std::string id = TextOf(feature, "id");
        const std::string type = TextOf(feature, "type");
        if (type == "Component") {
            const std::string part = TextOf(feature, "component");
            if (part.empty() || (Is(feature, "suppressed") && !Is(feature, "notLoaded"))) {
                continue;
            }
            if (Is(feature, "suppressed")) {
                notLoaded.insert(id);
            }
            partOf[TextOf(feature, "outputBody")] = part;
            ++counts[part];
            continue;
        }
        const auto original = partOf.find(TextOf(feature, "targetBody"));
        if (original == partOf.end() || type == "Constraint" || (Is(feature, "suppressed") && !notLoaded.contains(TextOf(feature, "suppressedWith")))) {
            continue;
        }
        const auto frames = feature.find("frames");
        const std::size_t copies = type == "Mirror" ? 1 : frames != feature.end() && frames->is_array() ? frames->size() : 0;
        const std::string part = original->second;
        counts[part] += static_cast<int>(copies);
        for (std::size_t i = 1; i <= copies; ++i) {
            partOf[id + "_copy" + std::to_string(i)] = part; // As CopyBodyId names them
        }
    }
    return counts;
}

std::optional<std::string> PathFrom(const std::string& model, const std::string& use) {
    const fs::path relative = FromUtf8(use);
    if (relative.is_absolute() || relative.has_root_name() || relative.has_root_directory()) {
        return std::nullopt;
    }
    const fs::path whole = (FromUtf8(model).parent_path() / relative).lexically_normal();
    if (whole.empty() || *whole.begin() == fs::path("..") || whole == fs::path(".")) {
        return std::nullopt;
    }
    return Utf8(whole);
}

std::string LinkFrom(const std::string& model, const std::string& path) {
    return Utf8(FromUtf8(path).lexically_relative(FromUtf8(model).parent_path()));
}

Structure Workspace::PartsList(Id file, int version, bool mayStore) {
    auto list = client_.PartsList(file, version);
    if (!mayStore || list.notCounted.empty()) {
        return list;
    }
    const QTemporaryDir folder;
    if (!folder.isValid()) {
        throw VaultError("There is no place for temporary files. " + folder.errorString().toStdString());
    }
    const fs::path place(folder.path().toStdU16String());
    std::vector<PartCounts> counts;
    int number = 0;
    for (const int at : list.notCounted) {
        const auto& item = list.items.at(static_cast<std::size_t>(at));
        Report(item.path, ++number, static_cast<int>(list.notCounted.size()));
        PartCounts count{item.file, item.version, {}, {}};
        try {
            const auto facts = ReadFacts(CopyTo(client_.FetchList({item.file}, item.version).front(), place));
            for (const auto& [use, times] : facts.counts) {
                if (const auto path = PathFrom(item.path, use)) {
                    count.parts[*path] += times;
                }
            }
            count.standard = facts.standardParts;
        } catch (const VaultError& error) {
            if (error.What() != VaultError::Kind::Refused) {
                throw;
            }
            count.parts.clear(); // A damaged file stays without numbers, and nobody has to read it again.
        }
        counts.push_back(std::move(count));
    }
    client_.StoreCounts(counts);
    return client_.PartsList(file, version);
}

} // namespace spark3d::services::pdm
