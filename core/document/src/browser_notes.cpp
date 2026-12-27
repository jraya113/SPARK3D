#include "spark3d/document/browser_notes.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr std::string_view kBodyPrefix = "body_";

template <class Map, class Keep>
void KeepOnly(Map& map, const Keep& keep) {
    std::erase_if(map, [&](const auto& entry) { return !keep(entry); });
}

/// What the record says, also about what is gone.
BrowserNotes Parse(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    BrowserNotes notes;
    try {
        const json j = json::parse(text);
        for (const auto& each : j.value("folders", json::array())) {
            notes.folders.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(),
                                     each.at("features").get<std::vector<std::string>>()});
        }
        notes.bodyNames = j.value("bodyNames", notes.bodyNames);
        notes.bodyColors = j.value("bodyColors", notes.bodyColors);
        notes.sketchShown = j.value("sketchShown", notes.sketchShown);
        notes.sharedSketches = j.value("sharedSketches", notes.sharedSketches);
        notes.sketchDimensions = j.value("sketchDimensions", notes.sketchDimensions);
    } catch (const json::exception&) {
        return {};
    }
    return notes;
}

std::set<std::string, std::less<>> BodyIds(const ICommandSession& session) {
    std::set<std::string, std::less<>> bodies;
    for (const auto& body : session.ListBodies()) {
        bodies.insert(body.id);
    }
    return bodies;
}

} // namespace

const BrowserFolder* BrowserNotes::FolderOf(std::string_view feature) const {
    const auto it = std::find_if(folders.begin(), folders.end(), [&](const auto& folder) {
        return std::find(folder.features.begin(), folder.features.end(), feature) != folder.features.end();
    });
    return it == folders.end() ? nullptr : &*it;
}

BrowserNotes ReadBrowserNotes(const ICommandSession& session) {
    BrowserNotes notes = Parse(session.Record(kBrowserRecord));
    if (notes == BrowserNotes{}) {
        return notes;
    }
    std::set<std::string, std::less<>> features;
    for (const auto& f : session.ListFeatures()) {
        features.insert(f.id);
    }
    const auto bodies = BodyIds(session);
    const auto isFeature = [&](const auto& id) { return features.contains(id); };
    for (auto& folder : notes.folders) {
        KeepOnly(folder.features, isFeature);
    }
    std::erase_if(notes.folders, [](const auto& folder) { return folder.features.empty(); });
    KeepOnly(notes.sharedSketches, isFeature);
    KeepOnly(notes.sketchDimensions, isFeature);
    KeepOnly(notes.sketchShown, [&](const auto& entry) { return features.contains(entry.first); });
    KeepOnly(notes.bodyNames, [&](const auto& entry) { return bodies.contains(entry.first); });
    KeepOnly(notes.bodyColors, [&](const auto& entry) { return bodies.contains(entry.first); });
    return notes;
}

std::string BrowserRecord(const BrowserNotes& notes) {
    if (notes == BrowserNotes{}) {
        return {};
    }
    json folders = json::array();
    for (const auto& folder : notes.folders) {
        folders.push_back({{"id", folder.id}, {"name", folder.name}, {"features", folder.features}});
    }
    const json j{{"folders", folders},
                 {"bodyNames", notes.bodyNames},
                 {"bodyColors", notes.bodyColors},
                 {"sketchShown", notes.sketchShown},
                 {"sharedSketches", notes.sharedSketches},
                 {"sketchDimensions", notes.sketchDimensions}};
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

CommandResult StoreBrowserNotes(ICommandSession& session, const BrowserNotes& changed) {
    // A body can be away for a while, such as when its feature is suppressed. It keeps its name and color.
    BrowserNotes notes = changed;
    BrowserNotes away = Parse(session.Record(kBrowserRecord));
    const auto bodies = BodyIds(session);
    std::erase_if(away.bodyNames, [&](const auto& entry) { return bodies.contains(entry.first); });
    std::erase_if(away.bodyColors, [&](const auto& entry) { return bodies.contains(entry.first); });
    notes.bodyNames.merge(away.bodyNames);
    notes.bodyColors.merge(away.bodyColors);
    return session.SetRecord(kBrowserRecord, BrowserRecord(notes));
}

std::string BodyName(const BrowserNotes& notes, const std::string& bodyId) {
    if (const auto own = notes.bodyNames.find(bodyId); own != notes.bodyNames.end()) {
        return own->second;
    }
    return bodyId.starts_with(kBodyPrefix) ? "Solid" + bodyId.substr(kBodyPrefix.size()) : bodyId;
}

bool IsAnySketch(FeatureType type) {
    return type == FeatureType::Sketch || type == FeatureType::Sketch3D;
}

const char* IconOfSpaceSketch(const FeatureNode& sketch) {
    const auto kind = sketch.parameters.find(param::kKind);
    switch (static_cast<SpaceSource>(kind == sketch.parameters.end() ? 0 : static_cast<int>(kind->second))) {
    case SpaceSource::Drawn: break;
    case SpaceSource::Helix: return "helix-curve";
    case SpaceSource::Projected: return "project-surface";
    case SpaceSource::Crossing: return "intersection-curve";
    case SpaceSource::Bridge: return "bridge-curve";
    }
    return "sketch-3d";
}

const char* IconOfMeshEdit(const FeatureNode& edit) {
    const auto kind = edit.parameters.find(param::kKind);
    switch (static_cast<MeshOperation>(kind == edit.parameters.end() ? 0 : static_cast<int>(kind->second))) {
    case MeshOperation::Combine: break;
    case MeshOperation::Cut: return "mesh-cut";
    case MeshOperation::Shell: return "mesh-shell";
    case MeshOperation::Smooth: return "mesh-smooth";
    case MeshOperation::Remesh: return "mesh-even";
    case MeshOperation::Reduce: return "mesh-reduce";
    case MeshOperation::Repair:
    case MeshOperation::Rebuild: return "mesh-repair";
    case MeshOperation::EraseAndFill: return "mesh-fill";
    case MeshOperation::Bridge: return "mesh-bridge";
    case MeshOperation::FromSolid: return "solid-to-mesh";
    case MeshOperation::Texture: return "mesh-texture";
    }
    return "mesh-combine";
}

bool IsSketchUsed(const std::vector<FeatureNode>& features, std::string_view sketch) {
    return std::any_of(features.begin(), features.end(), [&](const auto& f) {
        const auto& more = f.referenceFeatureIds; // The sketches of a loft, frame or pipe
        return !f.suppressed && (f.referenceFeatureId == sketch || std::find(more.begin(), more.end(), sketch) != more.end());
    });
}

bool IsSketchShown(const BrowserNotes& notes, const std::vector<FeatureNode>& features, std::string_view sketch) {
    const std::string id(sketch);
    if (const auto chosen = notes.sketchShown.find(id); chosen != notes.sketchShown.end()) {
        return chosen->second;
    }
    return notes.sharedSketches.contains(id) || !IsSketchUsed(features, sketch);
}

int AddFolder(BrowserNotes& notes, const std::string& name, const std::vector<std::string>& features) {
    int id = 1;
    for (const auto& folder : notes.folders) {
        id = std::max(id, folder.id + 1);
    }
    MoveToFolder(notes, features, 0);
    notes.folders.push_back({id, name, features});
    return id;
}

void MoveToFolder(BrowserNotes& notes, const std::vector<std::string>& features, int folder) {
    for (auto& each : notes.folders) {
        std::erase_if(each.features, [&](const auto& id) { return std::find(features.begin(), features.end(), id) != features.end(); });
        if (each.id == folder) {
            each.features.insert(each.features.end(), features.begin(), features.end());
        }
    }
    std::erase_if(notes.folders, [](const auto& each) { return each.features.empty(); });
}

} // namespace spark3d::document
