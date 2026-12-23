#pragma once

#include "feature_operations.hpp"
#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/component.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// A face, an edge, a point or a datum in the coordinates of its part. `part` is null for a body that was
/// modeled in the document. `forJoint` gives a point a direction, which a joint needs.
[[nodiscard]] kernel::Result<assembly::Datum> HeldItem(const std::vector<FeatureNode>& features,
                                                       const std::function<BodyView(std::string_view)>& findBody,
                                                       const ComponentPart* part, const std::string& bodyId,
                                                       const std::string& itemId, bool forJoint);

/// True for a work feature of the assembly that lies on something that is modeled or placed there.
[[nodiscard]] bool ItemNeedsBodies(const std::vector<FeatureNode>& features, const std::string& itemId);

} // namespace spark3d::document
