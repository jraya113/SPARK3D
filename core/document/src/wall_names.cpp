#include "wall_names.hpp"

#include "kept_names.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/faces_behind.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace spark3d::document {

namespace {

double ThickestWall(const FeatureNode& f) {
    double most = 0.0;
    for (const char* name : {param::kThickness, param::kThickness2, param::kOtherThickness}) {
        const auto found = f.parameters.find(name);
        most = found == f.parameters.end() ? most : std::max(most, std::abs(found->second));
    }
    return most;
}

/// The names of the faces of `from` behind each new wall of `body`, with "out:" before the name for a wall that was
/// added on the outside. Empty for its other faces. `from` is the body before the Shell or, in an older file, the finished
/// one itself. There a face that got a wall on its outside looks into the hollow, so the Shell tells the side.
std::vector<std::vector<std::string>> Behind(const FeatureNode& f, const BodyRecord& body, const BodyRecord& from) {
    const bool isFinished = &from == &body;
    const auto thickness = f.parameters.find(param::kThickness);
    const bool goesOutwards = thickness != f.parameters.end() && thickness->second > 0.0;
    const std::string prefix = PrefixOf(f, body, false);
    std::vector<int> allowed;
    for (const auto& face : from.faces) {
        if (!face.id.starts_with(prefix)) {
            allowed.push_back(face.currentIndex);
        }
    }
    std::ranges::sort(allowed);
    std::vector<std::size_t> walls;
    std::vector<int> indices;
    for (std::size_t i = 0; i < body.faces.size(); ++i) {
        if (HasOwnNumber(body.faces[i].id, prefix)) {
            walls.push_back(i);
            indices.push_back(body.faces[i].currentIndex);
        }
    }
    const auto found = kernel::FacesBehind(body.shape, indices, from.shape, allowed, ThickestWall(f));
    std::vector<std::vector<std::string>> out(body.faces.size());
    for (std::size_t w = 0; w < walls.size(); ++w) {
        auto& names = out[walls[w]];
        for (const auto& [index, looksSameWay] : found[w]) {
            names.push_back(((isFinished ? goesOutwards : looksSameWay) ? "out:" : "") + std::ranges::find(from.faces, index, &FaceRef::currentIndex)->id);
        }
        std::ranges::sort(names);
    }
    return out;
}

} // namespace

void KeepWallNames(FeatureNode& f, const BodyRecord& before, BodyRecord& body) {
    const auto behind = Behind(f, body, before);
    EditBoth(body.faces, body.usedIds,
             [&](auto& faces, auto& usedIds) { Keep(f, faces, behind, {PrefixOf(f, body, false)}, usedIds); });
    const auto beside = Beside(body); // By the names that the faces have now
    EditBoth(body.edges, body.usedIds,
             [&](auto& edges, auto& usedIds) { Keep(f, edges, beside, {PrefixOf(f, body, true), true}, usedIds); });
}

bool ReadWallNames(std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies) {
    bool isNew = false;
    for (auto& f : features) {
        if (f.type != FeatureType::Shell || !IsActive(f) || !f.madeNames.empty()) {
            continue;
        }
        const auto body = std::ranges::find(bodies, f.targetBodyId, &BodyRecord::id);
        if (body != bodies.end()) {
            Read(f, body->faces.Get(), Behind(f, *body, *body), {PrefixOf(f, *body, false)});
            Read(f, body->edges.Get(), Beside(*body), {PrefixOf(f, *body, true), true});
            isNew = isNew || !f.madeNames.empty();
        }
    }
    return isNew;
}

} // namespace spark3d::document
