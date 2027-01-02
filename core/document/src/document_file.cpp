#include "spark3d/document/document_file.hpp"

#include "animation_json.hpp"
#include "body_record.hpp"
#include "face_origins.hpp"
#include "feature_json.hpp"
#include "file_bytes.hpp"
#include "json_names.hpp"
#include "linked_copies.hpp"
#include "schema_migrations.hpp"
#include "stored_bodies.hpp"
#include "wall_names.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/json_texts.hpp"
#include "spark3d/package/package.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr const char* kFormatName = "SPARK3D document";

/// Stands for the features as they are in a file. A plain FNV-1a hash: it notices an edit by another
/// program, and is no protection against someone who changes both.
std::string HistoryOf(const json& document) {
    std::uint64_t hash = 0xcbf29ce484222325U;
    for (const char c : document.at("features").dump()) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3U;
    }
    std::array<char, 17> text{};
    std::snprintf(text.data(), text.size(), "%016llx", static_cast<unsigned long long>(hash));
    return text.data();
}

kernel::Result<json> DocumentToJson(const DocumentState& state) {
    using Out = kernel::Result<json>;
    try {
        json j;
        j["format"] = kFormatName;
        j["version"] = kDocumentFileVersion;
        j["nextFeature"] = state.nextFeatureNum;
        j["nextBody"] = state.nextBodyNum;
        j["features"] = json::array();
        for (const auto& f : state.features) {
            j["features"].push_back(ToJson(f));
        }
        j["parameters"] = state.parameterExpressions;
        j["boundaryGroups"] = json::array();
        for (const auto& g : state.boundaryGroups) {
            j["boundaryGroups"].push_back({{"name", g.groupName}, {"body", g.bodyId}, {"faces", g.faceIds}});
        }
        j["bodyVolumes"] = json::object();
        for (const auto& [body, volume] : state.bodyVolumes) {
            j["bodyVolumes"][body] = Finite(volume);
        }
        if (!state.configurations.rows.empty()) {
            json rows = json::array();
            for (const auto& row : state.configurations.rows) {
                rows.push_back({{"name", row.name}, {"parameters", row.parameters}, {"suppressed", row.suppressed}});
                if (!row.properties.empty()) {
                    rows.back()["properties"] = row.properties;
                }
                if (!row.versions.empty()) {
                    rows.back()["versions"] = row.versions;
                }
            }
            j["configurations"] = {{"parameters", state.configurations.parameters},
                                   {"features", state.configurations.features},
                                   {"active", state.configurations.active},
                                   {"rows", rows}};
            if (!state.configurations.components.empty()) {
                j["configurations"]["components"] = state.configurations.components;
            }
            if (!state.configurations.properties.empty()) {
                j["configurations"]["properties"] = state.configurations.properties;
            }
        }
        for (const auto& rule : state.rules) {
            j["rules"].push_back({{"name", rule.name}, {"text", rule.text}, {"enabled", rule.enabled}});
        }
        if (!state.records.empty()) {
            j["records"] = package::ValuesFor<json>(state.records);
        }
        if (!state.animation.actions.empty()) {
            j["animation"] = AnimationToJson(state.animation);
        }
        j["properties"] = package::ValuesFor<json>(state.properties);
        return Out::Success(std::move(j));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
}

kernel::Result<std::string> TextOf(const json& document) {
    try {
        return kernel::Result<std::string>::Success(document.dump(1));
    } catch (const std::exception& ex) { // Text that is not UTF-8
        return kernel::Result<std::string>::Failure(std::string("Cannot save: ") + ex.what());
    }
}

kernel::Result<DocumentState> DocumentFromJson(json j) {
    using Out = kernel::Result<DocumentState>;
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a Spark Designer document");
    }
    try {
        if (auto problem = Migrate(j, DocumentMigrations(), kDocumentFileVersion, "document"); !problem.empty()) {
            return Out::Failure(std::move(problem));
        }
        DocumentState state;
        state.nextFeatureNum = package::WholeNumber(j.at("nextFeature"));
        state.nextBodyNum = package::WholeNumber(j.at("nextBody"));
        for (const auto& f : j.at("features")) {
            state.features.push_back(FeatureFrom(f));
        }
        state.parameterExpressions = j.at("parameters").get<std::map<std::string, std::string>>();
        for (const auto& g : j.at("boundaryGroups")) {
            state.boundaryGroups.push_back({g.at("name").get<std::string>(), g.at("body").get<std::string>(),
                                            g.at("faces").get<std::vector<std::string>>()});
        }
        state.bodyVolumes = j.at("bodyVolumes").get<std::map<std::string, double>>();
        if (const auto table = j.find("configurations"); table != j.end()) {
            auto& to = state.configurations;
            to.parameters = table->at("parameters").get<std::vector<std::string>>();
            to.features = table->at("features").get<std::vector<std::string>>();
            to.active = table->at("active").get<std::string>();
            to.properties = table->value("properties", std::vector<std::string>());
            to.components = table->value("components", std::vector<std::string>());
            for (const auto& row : table->at("rows")) {
                auto& read = to.rows.emplace_back();
                read.name = row.at("name").get<std::string>();
                const auto formulas = row.at("parameters").get<std::map<std::string, std::string>>();
                const auto suppressed = row.at("suppressed").get<std::map<std::string, bool>>();
                for (const auto& name : to.parameters) {
                    read.parameters[name] = formulas.at(name);
                }
                for (const auto& id : to.features) {
                    read.suppressed[id] = suppressed.at(id);
                }
                const auto texts = row.value("properties", std::map<std::string, std::string>());
                for (const auto& name : to.properties) {
                    read.properties[name] = texts.at(name);
                }
                const auto versions = row.value("versions", std::map<std::string, std::string>());
                for (const auto& id : to.components) {
                    read.versions[id] = versions.at(id);
                }
            }
        }
        if (const auto rules = j.find("rules"); rules != j.end()) {
            for (const auto& rule : *rules) {
                state.rules.push_back({rule.at("name").get<std::string>(), rule.at("text").get<std::string>(),
                                       rule.at("enabled").get<bool>()});
            }
        }
        if (const auto records = j.find("records"); records != j.end()) {
            state.records = package::TextsFrom(*records);
        }
        if (const auto actions = j.find("animation"); actions != j.end()) {
            state.animation = AnimationFromJson(*actions);
        }
        state.properties = package::TextsFrom(j.at("properties"));
        return Out::Success(std::move(state));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The document is damaged: ") + ex.what());
    }
}

} // namespace

bool SameFeatures(const std::vector<FeatureNode>& a, const std::vector<FeatureNode>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        FeatureNode left = a[i];
        FeatureNode right = b[i];
        if (left.importedBrep == right.importedBrep) { // Often long, and usually shared
            left.importedBrep = nullptr;
            right.importedBrep = nullptr;
        }
        if (left.component != right.component || ToJson(left) != ToJson(right)) {
            return false;
        }
    }
    return true;
}

package::Kind KindOf(const DocumentState& state) {
    const auto started = state.properties.find(kAssemblyProperty);
    const bool isAssembly = (started != state.properties.end() && !started->second.empty()) ||
                            std::any_of(state.features.begin(), state.features.end(), [](const auto& f) { return f.type == FeatureType::Component; });
    return isAssembly ? package::Kind::Assembly : package::Kind::Part;
}

kernel::Result<std::string> SerializeDocument(const DocumentState& state) {
    const auto j = DocumentToJson(state);
    return j ? TextOf(j.value) : kernel::Result<std::string>::Failure(j.error);
}

kernel::Result<DocumentState> ParseDocument(std::string_view text) {
    return DocumentFromJson(json::parse(text, nullptr, false));
}

kernel::Result<bool> SaveDocument(const DocumentState& state, const std::filesystem::path& path, LinkedCopies copies) {
    using Out = kernel::Result<bool>;
    DocumentState written = state;
    auto linked = NoteLinkedParts(written.features, path, copies);
    for (auto& f : written.features) {
        if (!f.componentFile.empty() && !generators::IsLibraryKey(f.componentFile)) {
            f.componentFile = NameFrom(path, f.componentFile);
        }
    }
    NamePointCloudsFrom(written.records, path);
    const auto j = DocumentToJson(written);
    const auto text = j ? TextOf(j.value) : kernel::Result<std::string>::Failure(j.error);
    if (!text) {
        return Out::Failure(text.error);
    }
    std::vector<package::Entry> entries{{std::string(package::kDocumentEntry), text.value, kDocumentFileVersion}};
    if (state.finished && SameFeatures(state.finished->features, state.features)) {
        const std::string history = HistoryOf(j.value);
        auto shapes = state.finished->displayOnly ? StoreShownBodies(*state.finished, history, written.features, path)
                                                  : StoreBodies(*state.finished, history);
        std::move(shapes.begin(), shapes.end(), std::back_inserter(entries));
    }
    std::move(linked.begin(), linked.end(), std::back_inserter(entries));
    return SaveEntries(path, KindOf(state), entries, "document");
}

kernel::Result<std::string> ReadDocumentText(const std::filesystem::path& path) {
    using Out = kernel::Result<std::string>;
    auto opened = OpenEntries(path, package::kDocumentEntry, "document");
    return opened ? Out::Success(std::move(opened.value.text)) : Out::Failure(opened.error);
}

namespace {

/// The document of a file, with its finished bodies when they still belong to it, and with whole paths of other files
kernel::Result<DocumentState> ReadState(const std::filesystem::path& path) {
    const auto opened = OpenEntries(path, package::kDocumentEntry, "document");
    if (!opened) {
        return kernel::Result<DocumentState>::Failure(opened.error);
    }
    json j = json::parse(opened.value.text, nullptr, false);
    const auto& entries = opened.value.entries;
    // Of the features as they are in the file, before an older version is brought up to date
    const bool hasBodies = entries && entries->Has(package::kShapesEntry) && j.is_object() && j.contains("features");
    const std::string history = hasBodies ? HistoryOf(j) : std::string();
    auto state = DocumentFromJson(std::move(j));
    if (state && hasBodies) {
        state.value.finished = ReadBodies(*entries, history, state.value);
        const auto readNames = [&] {
            const bool hasWalls = ReadWallNames(state.value.features, state.value.finished->bodies);
            return ReadOrigins(state.value.features, state.value.finished->bodies) || hasWalls;
        };
        if (state.value.finished && readNames()) {
            auto finished = std::make_shared<FinishedBodies>(*state.value.finished);
            finished->features = state.value.features;
            state.value.finished = std::move(finished);
        }
    }
    if (!state) {
        return state;
    }
    for (auto& f : state.value.features) {
        if (!f.componentFile.empty() && !generators::IsLibraryKey(f.componentFile)) {
            f.componentFile = LinkedFile(path, f.componentFile);
        }
    }
    if (entries) {
        UseCopies(state.value.features, *entries, path);
    }
    return state;
}

} // namespace

kernel::Result<DocumentState> LoadDocumentWithoutParts(const std::filesystem::path& path, ComponentLibrary& library) {
    auto state = ReadState(path);
    if (!state) {
        return state;
    }
    FindPointClouds(state.value.records, path);
    for (auto& f : state.value.features) {
        if (!library.TakesCopies()) {
            f.componentCopy.clear();
        }
        if (!f.componentFile.empty()) {
            f.component = f.type == FeatureType::Component && !generators::IsLibraryKey(f.componentFile) ? library.StandIn(f)
                                                                                                         : library.Load(f);
        }
    }
    return state;
}

kernel::Result<kernel::Shape> ReadPartShape(const std::filesystem::path& path) {
    using Out = kernel::Result<kernel::Shape>;
    auto state = ReadState(path);
    if (!state) {
        return Out::Failure(state.error);
    }
    std::vector<kernel::Shape> shapes;
    if (const auto& stored = state.value.finished) {
        for (const auto& body : stored->bodies) {
            shapes.push_back(body.shape);
        }
    }
    if (shapes.empty()) {
        ComponentLibrary library;
        for (auto& f : state.value.features) {
            if (!f.componentFile.empty()) {
                if (!generators::IsLibraryKey(f.componentFile)) {
                    return Out::Failure("The document uses other files");
                }
                f.component = library.Load(f);
            }
        }
        DocumentSession session;
        if (const auto opened = session.LoadState(state.value); !opened.ok) {
            return Out::Failure(opened.error);
        }
        for (const auto& body : session.ListBodies()) {
            if (auto shape = session.GetBodyShape(body.id)) {
                shapes.push_back(std::move(shape.value));
            }
        }
    }
    return shapes.empty() ? Out::Failure("The document has no bodies") : kernel::MakeCompound(shapes);
}

void LeaveOutParts(DocumentState& state, const std::set<std::string>& featureIds, ComponentLibrary& library) {
    const auto* version = state.configurations.Find(state.configurations.active);
    const auto isOff = [&](const std::string& id) {
        const auto cell = version ? version->suppressed.find(id) : std::map<std::string, bool>::const_iterator{};
        return version && cell != version->suppressed.end() && cell->second;
    };
    for (auto& f : state.features) {
        if (f.type != FeatureType::Component) {
            continue;
        }
        if (featureIds.contains(f.id) && (!f.suppressed || f.notLoaded)) {
            f.suppressed = f.notLoaded = true;
            f.suppressedWith.clear();
            f.component = library.StandIn(f);
            continue;
        }
        if (std::exchange(f.notLoaded, false)) {
            f.suppressed = isOff(f.id);
            for (auto& other : state.features) {
                if (!f.suppressed && other.suppressedWith == f.id) {
                    other.suppressed = isOff(other.id);
                    other.suppressedWith.clear();
                }
            }
        }
        if (f.component && f.component->read) {
            f.component = library.Load(f);
        }
    }
}

kernel::Result<DocumentState> LoadDocument(const std::filesystem::path& path, ComponentLibrary* library) {
    ComponentLibrary own;
    auto& used = library ? *library : own;
    auto state = LoadDocumentWithoutParts(path, used);
    if (state) {
        LeaveOutParts(state.value, {}, used);
    }
    return state;
}

} // namespace spark3d::document
