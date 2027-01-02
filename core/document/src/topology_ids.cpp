#include "topology_ids.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

double VecDot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

kernel::Vec3 NormalizeOrDefault(const kernel::Vec3& v, const kernel::Vec3& fallback) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= 1.0e-12) {
        return fallback;
    }
    return {v.x / len, v.y / len, v.z / len};
}

double Distance(const kernel::Vec3& a, const kernel::Vec3& b) {
    const kernel::Vec3 d{a.x - b.x, a.y - b.y, a.z - b.z};
    return std::sqrt(VecDot(d, d));
}

double Diagonal(const kernel::BoundingBox& box) {
    return Distance(box.min, box.max);
}

double SizeOf(const kernel::FaceInfo& face) { return face.area; }
double SizeOf(const kernel::EdgeInfo& edge) { return edge.length; }
kernel::Vec3 CenterOf(const kernel::FaceInfo& face) { return face.centroid; }
kernel::Vec3 CenterOf(const kernel::EdgeInfo& edge) { return edge.midpoint; }

/// Whether two faces could be the same one, going by shape alone.
bool LooksAlike(const kernel::FaceInfo& a, const kernel::FaceInfo& b) {
    return a.surfaceType == b.surfaceType &&
           (a.surfaceType != kernel::FaceSurfaceType::Plane || VecDot(a.normal, b.normal) >= 0.99);
}

bool LooksAlike(const kernel::EdgeInfo& a, const kernel::EdgeInfo& b) {
    const auto direction = [](const kernel::EdgeInfo& e) {
        return NormalizeOrDefault(
            {e.bounds.SizeX(), e.bounds.SizeY(), e.bounds.SizeZ()}, {1.0, 0.0, 0.0});
    };
    return VecDot(direction(a), direction(b)) >= 0.85;
}

/// For bodies that were replaced without a history: pairs each old item with the nearest similar
/// new one, but never further away than its own size.
template <typename Ref, typename Info>
std::vector<std::vector<int>> PairByPosition(
    const std::vector<Ref>& oldRefs, const std::vector<Info>& newInfos) {
    struct Candidate {
        double distance;
        std::size_t oldItem;
        std::size_t newItem;
    };
    std::vector<Candidate> candidates;
    for (std::size_t o = 0; o < oldRefs.size(); ++o) {
        for (std::size_t n = 0; n < newInfos.size(); ++n) {
            const double distance = Distance(CenterOf(oldRefs[o].info), CenterOf(newInfos[n]));
            if (distance <= Diagonal(oldRefs[o].info.bounds) &&
                LooksAlike(oldRefs[o].info, newInfos[n])) {
                candidates.push_back({distance, o, n});
            }
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.distance < b.distance;
    });
    std::vector<std::vector<int>> links(oldRefs.size());
    std::vector<bool> taken(newInfos.size(), false);
    for (const auto& c : candidates) {
        if (links[c.oldItem].empty() && !taken[c.newItem]) {
            links[c.oldItem].push_back(static_cast<int>(c.newItem));
            taken[c.newItem] = true;
        }
    }
    return links;
}

/// Gives every new face or edge an ID. `links[i]` lists what old item `i` became.
/// - An old item passes its ID to one new item. The nearest one gets it after a split, and the
///   largest old item wins after a merge.
/// - The other pieces of a split get the old ID with ".s0", ".s1" and so on.
/// - All else is new, and is named after the feature that made it.
template <typename Ref, typename Info>
std::vector<Ref> AssignIds(
    const std::vector<Ref>& oldRefs,
    const std::vector<Info>& newInfos,
    const std::vector<std::vector<int>>& links,
    const std::string& newIdPrefix,
    const std::string& sourceFeatureId,
    std::set<std::string>& usedIds) {
    std::vector<std::size_t> bySize(oldRefs.size());
    for (std::size_t i = 0; i < bySize.size(); ++i) {
        bySize[i] = i;
    }
    std::stable_sort(bySize.begin(), bySize.end(), [&](std::size_t a, std::size_t b) {
        return SizeOf(oldRefs[a].info) > SizeOf(oldRefs[b].info) * (1.0 + 1.0e-9);
    });

    std::vector<Ref> refs(newInfos.size());
    for (const std::size_t o : bySize) {
        Ref* nearest = nullptr;
        double nearestDistance = std::numeric_limits<double>::max();
        for (const int n : links[o]) {
            const auto index = static_cast<std::size_t>(n);
            const double distance = Distance(CenterOf(oldRefs[o].info), CenterOf(newInfos[index]));
            if (refs[index].id.empty() && distance < nearestDistance - 1.0e-9) {
                nearest = &refs[index];
                nearestDistance = distance;
            }
        }
        if (nearest != nullptr) {
            nearest->id = oldRefs[o].id;
            nearest->parentId = oldRefs[o].parentId;
            nearest->role = TopoRole::Modified;
        }
    }
    // Counts on for each prefix. Starting over would take minutes for a body with many faces.
    std::map<std::string, int> nextNumbers;
    const auto nextFreeId = [&usedIds, &nextNumbers](const std::string& prefix) {
        int& number = nextNumbers[prefix];
        std::string id;
        do {
            id = prefix + std::to_string(number++);
        } while (!usedIds.insert(id).second);
        return id;
    };
    for (const std::size_t o : bySize) {
        for (const int n : links[o]) {
            Ref& ref = refs[static_cast<std::size_t>(n)];
            if (ref.id.empty()) {
                ref.id = nextFreeId(oldRefs[o].id + ".s");
                ref.parentId = oldRefs[o].id;
                ref.role = TopoRole::Split;
            }
        }
    }
    for (std::size_t n = 0; n < refs.size(); ++n) {
        Ref& ref = refs[n];
        if (ref.id.empty()) {
            ref.id = nextFreeId(newIdPrefix);
            ref.role = TopoRole::Generated;
        }
        ref.sourceFeatureId = sourceFeatureId;
        ref.currentIndex = newInfos[n].index;
        ref.info = newInfos[n];
    }
    return refs;
}

} // namespace

std::vector<std::vector<int>> MatchByPosition(const std::vector<FaceRef>& oldRefs, const std::vector<kernel::FaceInfo>& newInfos) {
    return PairByPosition(oldRefs, newInfos);
}

std::vector<std::vector<int>> MatchByPosition(const std::vector<EdgeRef>& oldRefs, const std::vector<kernel::EdgeInfo>& newInfos) {
    return PairByPosition(oldRefs, newInfos);
}

void UpdateTopologyIds(
    BodyRecord& body,
    const kernel::Shape& newShape,
    const std::string& sourceFeatureId,
    const kernel::TopologyHistory* history) {
    const auto newFaces = kernel::KernelAdapter::EnumerateFaces(newShape);
    const auto newEdges = kernel::KernelAdapter::EnumerateEdges(newShape);
    // Naming later items after their feature keeps their IDs the same when an earlier feature
    // gains or loses faces.
    const std::string owner = body.faces.empty() ? "" : sourceFeatureId + "/";
    body.usedIds.Edit([&](auto& usedIds) {
        body.faces = AssignIds(
            body.faces.Get(), newFaces, history ? history->faces : MatchByPosition(body.faces, newFaces),
            body.id + "/face/" + owner, sourceFeatureId, usedIds);
        body.edges = AssignIds(
            body.edges.Get(), newEdges, history ? history->edges : MatchByPosition(body.edges, newEdges),
            body.id + "/edge/" + owner, sourceFeatureId, usedIds);
    });
    body.shape = newShape;
}

void MoveBody(BodyRecord& body, const kernel::Shape& movedShape) {
    const auto faces = kernel::KernelAdapter::EnumerateFaces(movedShape);
    const auto edges = kernel::KernelAdapter::EnumerateEdges(movedShape);
    const auto describe = [](const auto& infos) {
        return [&infos](auto& refs) {
            for (auto& ref : refs) {
                ref.info = infos.at(static_cast<std::size_t>(ref.currentIndex));
            }
        };
    };
    body.faces.Edit(describe(faces));
    body.edges.Edit(describe(edges));
    body.shape = movedShape;
    body.openBends = nullptr; // They know their old place only.
}

BodyRecord CopyOf(const BodyRecord& original, std::string id, std::string name, const kernel::Shape& shape,
                  bool rigid) {
    BodyRecord copy = original;
    const auto own = [&](const std::string& itemId) {
        return itemId.starts_with(original.id + "/") ? id + itemId.substr(original.id.size()) : itemId;
    };
    const auto rename = [&](auto& refs) {
        for (auto& ref : refs) {
            ref.id = own(ref.id);
        }
    };
    copy.faces.Edit(rename);
    copy.edges.Edit(rename);
    std::set<std::string> usedIds;
    for (const auto& used : original.usedIds) {
        usedIds.insert(own(used));
    }
    copy.usedIds = std::move(usedIds);
    copy.id = std::move(id);
    copy.name = std::move(name);
    MoveBody(copy, shape);
    if (rigid && original.valid == original.shape.Impl()) {
        copy.valid = shape.Impl();
    }
    return copy;
}

} // namespace spark3d::document
