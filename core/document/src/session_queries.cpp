#include "document_session_impl.hpp"

#include "feature_operations.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "target_bodies.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

std::vector<FeatureNode> DocumentSession::ListFeatures() const {
    return impl_->features;
}

std::optional<FeatureNode> DocumentSession::GetFeature(std::string_view featureId) const {
    const FeatureNode* f = impl_->FindFeature(featureId);
    if (!f) {
        return std::nullopt;
    }
    return *f;
}

std::optional<double> DocumentSession::GetParameter(
    std::string_view featureId,
    std::string_view paramName) const {
    const FeatureNode* f = impl_->FindFeature(featureId);
    if (!f) {
        return std::nullopt;
    }
    const auto it = f->parameters.find(std::string(paramName));
    if (it == f->parameters.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<BodySummary> DocumentSession::ListBodies() const {
    std::vector<BodySummary> out;
    out.reserve(impl_->bodies.size());
    for (const auto& b : impl_->bodies) {
        BodySummary s;
        s.id = b.id;
        s.name = b.name;
        s.faceCount = static_cast<int>(b.faces.size());
        s.edgeCount = static_cast<int>(b.edges.size());
        if (!b.measured.of || b.measured.of != b.shape.Impl()) {
            const auto vol = kernel::KernelAdapter::ComputeVolume(b.shape);
            const auto bb = kernel::KernelAdapter::ComputeBoundingBox(b.shape);
            b.measured = {b.shape.Impl(), vol ? vol.value : 0.0, bb ? bb.value : kernel::BoundingBox{}};
        }
        s.volume = b.measured.volume;
        s.bounds = b.measured.bounds;
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<FaceRef> DocumentSession::ListFaces(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    return b ? b->faces.Get() : std::vector<FaceRef>{};
}

std::vector<EdgeRef> DocumentSession::ListEdges(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    return b ? b->edges.Get() : std::vector<EdgeRef>{};
}

kernel::Result<kernel::Shape> DocumentSession::GetBodyShape(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return kernel::Result<kernel::Shape>::Failure(
            "Body not found: '" + std::string(bodyId) + "'");
    }
    return kernel::Result<kernel::Shape>::Success(b->shape);
}

kernel::Result<double> DocumentSession::GetBodyVolume(std::string_view bodyId) const {
    const auto shape = GetBodyShape(bodyId);
    if (!shape) {
        return kernel::Result<double>::Failure(shape.error);
    }
    return kernel::KernelAdapter::ComputeVolume(shape.value);
}

kernel::Result<kernel::BoundingBox> DocumentSession::GetBodyBoundingBox(
    std::string_view bodyId) const {
    const auto shape = GetBodyShape(bodyId);
    if (!shape) {
        return kernel::Result<kernel::BoundingBox>::Failure(shape.error);
    }
    return kernel::KernelAdapter::ComputeBoundingBox(shape.value);
}

std::optional<int> DocumentSession::ResolveFaceIndex(
    std::string_view bodyId,
    std::string_view faceId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return std::nullopt;
    }
    return ResolveFace(*b, faceId);
}

std::optional<int> DocumentSession::ResolveEdgeIndex(
    std::string_view bodyId,
    std::string_view edgeId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return std::nullopt;
    }
    return ResolveEdge(*b, edgeId);
}

kernel::Result<kernel::Plane3> DocumentSession::GetFacePlane(
    std::string_view bodyId,
    std::string_view faceId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        return kernel::Result<kernel::Plane3>::Failure(
            "GetFacePlane: body not found: '" + std::string(bodyId) + "'");
    }
    for (const auto& f : b->faces) {
        if (f.id == faceId) {
            if (f.info.surfaceType != kernel::FaceSurfaceType::Plane) {
                return kernel::Result<kernel::Plane3>::Failure(
                    "GetFacePlane: face is not planar: '" + std::string(faceId) + "'");
            }
            return kernel::Result<kernel::Plane3>::Success(PlacePlaneOf(f.info));
        }
    }
    return kernel::Result<kernel::Plane3>::Failure(
        "GetFacePlane: face ID not found: '" + std::string(faceId) + "'");
}

bool DocumentSession::AssignBoundaryGroup(
    std::string_view groupName,
    std::string_view bodyId,
    const std::vector<std::string>& faceIds) {
    if (groupName.empty() || bodyId.empty() || impl_->unedited) {
        return false;
    }
    for (auto& g : impl_->boundaryGroups) {
        if (g.groupName == groupName) {
            g.bodyId = std::string(bodyId);
            g.faceIds = faceIds;
            return true;
        }
    }
    impl_->boundaryGroups.push_back({std::string(groupName), std::string(bodyId), faceIds});
    return true;
}

std::vector<BoundaryGroupBinding> DocumentSession::ListBoundaryGroups() const {
    return impl_->boundaryGroups;
}

std::vector<int> DocumentSession::ResolveBoundaryFaceIndices(std::string_view groupName) const {
    std::vector<int> out;
    for (const auto& g : impl_->boundaryGroups) {
        if (g.groupName != groupName) {
            continue;
        }
        const BodyRecord* b = impl_->FindBody(g.bodyId);
        if (!b) {
            return out;
        }
        for (const auto& fid : g.faceIds) {
            if (const auto idx = ResolveFace(*b, fid)) {
                out.push_back(*idx);
            }
        }
        break;
    }
    return out;
}

kernel::ValidationReport DocumentSession::ValidateBody(std::string_view bodyId) const {
    const BodyRecord* b = impl_->FindBody(bodyId);
    if (!b) {
        kernel::ValidationReport r;
        r.message = "Body not found: '" + std::string(bodyId) + "'";
        return r;
    }
    return kernel::KernelAdapter::Validate(b->shape);
}

bool DocumentSession::ValidateAll(std::string* errorOut) const {
    std::string err;
    const bool ok = impl_->ValidateAllBodies(err);
    if (!ok && errorOut) {
        *errorOut = err;
    }
    return ok;
}

} // namespace spark3d::document
