#include "target_bodies.hpp"

#include "spark3d/kernel/shape_placement.hpp"
#include "topology_ids.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

BodyRecord* TargetBodies::Find(std::string_view id) {
    for (auto& b : bodies_) {
        if (b.id == id) {
            return &b;
        }
    }
    return nullptr;
}

BodyRecord& TargetBodies::Put(const std::string& id,
                              const std::string& name,
                              const kernel::Shape& shape,
                              const kernel::TopologyHistory* shapeHistory) {
    if (BodyRecord* existing = Find(id)) {
        UpdateTopologyIds(*existing, shape, featureId_, shapeHistory);
        return *existing;
    }
    BodyRecord rec;
    rec.id = id;
    rec.name = name.empty() ? id : name;
    UpdateTopologyIds(rec, shape, featureId_);
    bodies_.push_back(std::move(rec));
    return bodies_.back();
}

std::string OutputOf(const FeatureNode& f) {
    return f.outputBodyId.empty() ? f.targetBodyId : f.outputBodyId;
}

std::optional<int> ResolveFace(const BodyRecord& b, std::string_view faceId) {
    for (const auto& f : b.faces) {
        if (f.id == faceId) {
            return f.currentIndex;
        }
    }
    return std::nullopt;
}

std::optional<int> ResolveEdge(const BodyRecord& b, std::string_view edgeId) {
    for (const auto& e : b.edges) {
        if (e.id == edgeId) {
            return e.currentIndex;
        }
    }
    return std::nullopt;
}

kernel::Result<std::vector<int>> EdgesToChange(const FeatureNode& f, const BodyRecord& body) {
    using Out = kernel::Result<std::vector<int>>;
    std::vector<int> found;
    for (const auto& id : f.targetEdgeIds) {
        const auto index = ResolveEdge(body, id);
        if (!index) {
            return Out::Failure("Edge ID not found: '" + id + "'");
        }
        found.push_back(*index);
    }
    for (const auto& id : f.targetFaceIds) {
        const auto index = ResolveFace(body, id);
        if (!index) {
            return Out::Failure("Face ID not found: '" + id + "'");
        }
        for (const int edge : kernel::EdgesOfFace(body.shape, *index)) {
            if (std::find(found.begin(), found.end(), edge) == found.end()) {
                found.push_back(edge);
            }
        }
    }
    return Out::Success(std::move(found));
}

} // namespace spark3d::document
