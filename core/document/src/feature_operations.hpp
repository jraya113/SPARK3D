#pragma once

#include "spark3d/document/document_types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// Read access to one body of the model while a feature is evaluated.
struct BodyView {
    const kernel::Shape* shape = nullptr;
    const std::vector<FaceRef>* faces = nullptr;
    const std::vector<EdgeRef>* edges = nullptr;
};

struct FeatureContext {
    std::function<BodyView(std::string_view bodyId)> findBody; // Null shape when there is none
    std::vector<FeatureNode> earlierFeatures;                  // In history order
};

struct FeatureOutcome {
    kernel::Shape shape; // Null when the feature leaves every body as it is
    std::vector<std::string> removedBodyIds;
    bool onlyMoved = false; // The same faces and edges in the same order, at another place
    /// Where the faces and edges of the target body went. Empty when that is not known.
    std::optional<kernel::TopologyHistory> history;
};

/// True for the features evaluated here rather than in DocumentSession itself.
[[nodiscard]] bool IsShapeOperation(FeatureType type);

/// Computes what a feature makes of the current bodies, without changing them. Fails when the
/// feature would have no effect, so a command never reports success for nothing.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateShapeOperation(
    const FeatureNode& feature, const FeatureContext& context);

/// Center, normal and a fixed in-plane X direction of a planar face.
[[nodiscard]] kernel::Plane3 PlaneOfFace(const kernel::FaceInfo& face);

} // namespace spark3d::document
