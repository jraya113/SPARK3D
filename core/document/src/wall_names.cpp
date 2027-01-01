#include "wall_names.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/faces_behind.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace spark3d::document {

namespace {

/// What UpdateTopologyIds puts before the number of a new face or edge
std::string PrefixOf(const FeatureNode& f, const BodyRecord& body, bool isEdge) {
    return body.id + (isEdge ? "/edge/" : "/face/") + f.id + "/";
}

bool HasOwnNumber(const std::string& id, const std::string& prefix) {
    return id.size() > prefix.size() && id.starts_with(prefix) &&
           std::all_of(id.begin() + static_cast<std::ptrdiff_t>(prefix.size()), id.end(), [](char c) { return c >= '0' && c <= '9'; });
}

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

/// The names of the faces at each edge.
std::vector<std::vector<std::string>> Beside(const BodyRecord& body) {
    const auto around = kernel::FacesAtEdges(body.shape);
    std::vector<std::vector<std::string>> out(body.edges.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (const int index : around.at(static_cast<std::size_t>(body.edges[i].currentIndex))) {
            out[i].push_back(std::ranges::find(body.faces, index, &FaceRef::currentIndex)->id);
        }
        std::ranges::sort(out[i]);
    }
    return out;
}

/// From 0 for nothing in common to 1 for the same. Both are sorted.
double Likeness(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::string> both;
    std::ranges::set_intersection(a, b, std::back_inserter(both));
    return both.empty() ? 0.0 : static_cast<double>(both.size()) / static_cast<double>(a.size() + b.size() - both.size());
}

/// Pairs the items in `made` with the names that are kept. The most alike come first, and equal ones stay in their order.
template <typename Ref>
std::vector<const MadeName*> Pair(const std::vector<MadeName>& kept, const std::vector<Ref>& refs, const std::vector<std::size_t>& made,
                                  const std::vector<std::vector<std::string>>& from, bool isEdge) {
    std::vector<std::tuple<double, std::size_t, std::size_t>> candidates;
    for (std::size_t k = 0; k < kept.size(); ++k) {
        for (const std::size_t item : made) {
            if (const double like = kept[k].isEdge == isEdge ? Likeness(kept[k].from, from[item]) : 0.0; like > 0.0) {
                candidates.emplace_back(-like, k, item);
            }
        }
    }
    std::ranges::sort(candidates);
    std::vector<const MadeName*> names(refs.size(), nullptr);
    std::set<std::size_t> taken;
    for (const auto& [like, k, item] : candidates) {
        if (!names[item] && taken.insert(k).second) {
            names[item] = &kept[k];
        }
    }
    return names;
}

template <typename Ref>
void Keep(FeatureNode& f, std::vector<Ref>& refs, const std::vector<std::vector<std::string>>& from, const std::string& prefix, bool isEdge,
          std::set<std::string>& usedIds) {
    std::vector<std::size_t> made;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        if (HasOwnNumber(refs[i].id, prefix)) {
            made.push_back(i);
            usedIds.erase(refs[i].id);
        }
    }
    const auto names = Pair(f.madeNames, refs, made, from, isEdge);
    std::vector<MadeName> kept = f.madeNames;
    if (std::ranges::all_of(made, [&](std::size_t i) { return names[i] == nullptr; })) {
        std::erase_if(kept, [&](const MadeName& name) { return name.isEdge == isEdge; }); // They are of another body.
    }
    std::set<std::string> reserved = usedIds;
    for (const MadeName& name : kept) {
        reserved.insert(name.id);
    }
    int next = 0;
    for (const std::size_t i : made) {
        if (names[i]) {
            refs[i].id = names[i]->id;
        } else {
            do {
                refs[i].id = prefix + std::to_string(next++);
            } while (!reserved.insert(refs[i].id).second);
            if (!from[i].empty()) {
                kept.push_back({refs[i].id, from[i], isEdge});
            }
        }
        usedIds.insert(refs[i].id);
    }
    f.madeNames = std::move(kept);
}

template <typename Ref>
void Read(FeatureNode& f, const std::vector<Ref>& refs, const std::vector<std::vector<std::string>>& from, const std::string& prefix, bool isEdge) {
    for (std::size_t i = 0; i < refs.size(); ++i) {
        if (HasOwnNumber(refs[i].id, prefix) && !from[i].empty()) {
            f.madeNames.push_back({refs[i].id, from[i], isEdge});
        }
    }
}

} // namespace

void KeepWallNames(FeatureNode& f, const BodyRecord& before, BodyRecord& body) {
    Keep(f, body.faces, Behind(f, body, before), PrefixOf(f, body, false), false, body.usedIds);
    Keep(f, body.edges, Beside(body), PrefixOf(f, body, true), true, body.usedIds);
}

bool ReadWallNames(std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies) {
    bool isNew = false;
    for (auto& f : features) {
        if (f.type != FeatureType::Shell || !IsActive(f) || !f.madeNames.empty()) {
            continue;
        }
        const auto body = std::ranges::find(bodies, f.targetBodyId, &BodyRecord::id);
        if (body != bodies.end()) {
            Read(f, body->faces, Behind(f, *body, *body), PrefixOf(f, *body, false), false);
            Read(f, body->edges, Beside(*body), PrefixOf(f, *body, true), true);
            isNew = isNew || !f.madeNames.empty();
        }
    }
    return isNew;
}

} // namespace spark3d::document
