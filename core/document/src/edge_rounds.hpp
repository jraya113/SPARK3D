#pragma once

#include "spark3d/document/document_types.hpp"

#include <vector>

namespace spark3d::document {

/// What a Fillet makes of a body. `edges` are the indices of its targetEdgeIds in their order, then those
/// around its targetFaceIds.
[[nodiscard]] kernel::Result<kernel::Shape> RoundEdges(
    const FeatureNode& feature, const kernel::Shape& body, const std::vector<int>& edges, kernel::TopologyHistory& history);

/// The same for a full round. `faces` are the indices of its targetFaceIds.
[[nodiscard]] kernel::Result<kernel::Shape> RoundFully(
    const FeatureNode& feature, const kernel::Shape& body, const std::vector<int>& faces, kernel::TopologyHistory& history);

[[nodiscard]] bool IsFullRound(const FeatureNode& feature);

} // namespace spark3d::document
