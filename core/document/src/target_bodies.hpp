#pragma once

#include "body_record.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The bodies that a feature is built on, and where it puts its own. Private to core/document.
class TargetBodies {
public:
    /// Both have to live as long as this.
    TargetBodies(std::vector<BodyRecord>& bodies, const std::string& featureId) : bodies_(bodies), featureId_(featureId) {}

    [[nodiscard]] std::vector<BodyRecord>& All() { return bodies_; }
    [[nodiscard]] BodyRecord* Find(std::string_view id);

    /// Gives the body with this ID another shape, or adds a new one.
    BodyRecord& Put(const std::string& id,
                    const std::string& name,
                    const kernel::Shape& shape,
                    const kernel::TopologyHistory* shapeHistory = nullptr);

private:
    std::vector<BodyRecord>& bodies_;
    const std::string& featureId_;
};

/// The body that a feature makes, or else the one that it changes.
[[nodiscard]] std::string OutputOf(const FeatureNode& f);

[[nodiscard]] std::optional<int> ResolveFace(const BodyRecord& b, std::string_view faceId);
[[nodiscard]] std::optional<int> ResolveEdge(const BodyRecord& b, std::string_view edgeId);

/// The edges in f.targetEdgeIds and those around f.targetFaceIds. Empty with an error.
[[nodiscard]] kernel::Result<std::vector<int>> EdgesToChange(const FeatureNode& f, const BodyRecord& body);

} // namespace spark3d::document
