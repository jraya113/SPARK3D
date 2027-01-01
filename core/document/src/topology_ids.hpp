#pragma once

#include "body_record.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

// The IDs of faces and edges, and how they stay the same when a body changes. Private to core/document.

/// For bodies that were replaced without a history: pairs each old item with the nearest similar
/// new one, but never further away than its own size. Lists what each old item became.
[[nodiscard]] std::vector<std::vector<int>> MatchByPosition(
    const std::vector<FaceRef>& oldRefs, const std::vector<kernel::FaceInfo>& newInfos);
[[nodiscard]] std::vector<std::vector<int>> MatchByPosition(
    const std::vector<EdgeRef>& oldRefs, const std::vector<kernel::EdgeInfo>& newInfos);

/// Puts `newShape` into `body` and carries the IDs of its faces and edges over. `history` comes
/// from the kernel operation that made `newShape` out of the body's current shape.
void UpdateTopologyIds(
    BodyRecord& body,
    const kernel::Shape& newShape,
    const std::string& sourceFeatureId,
    const kernel::TopologyHistory* history = nullptr);

/// Puts a body at another place. Every face and edge keeps its ID, also when it now points in
/// another direction.
void MoveBody(BodyRecord& body, const kernel::Shape& movedShape);

/// Another body with the same faces and edges. Their IDs only differ in the ID of the body.
[[nodiscard]] BodyRecord CopyOf(const BodyRecord& original, std::string id, std::string name, const kernel::Shape& shape,
                                bool rigid);

} // namespace spark3d::document
