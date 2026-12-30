#pragma once

#include "body_record.hpp"
#include "feature_operations.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// An EditFaces feature.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateFaceEdit(const FeatureNode& feature, const FeatureContext& context);

/// Why a DeleteFaces feature did not do its work, or empty when its faces are gone from `bodies`. Open CASCADE
/// leaves a face where it is, without an error, when the faces around it cannot close the gap. Only for a new
/// or changed feature: in an older document such a step does nothing, and the document has to open.
[[nodiscard]] std::string WhyFacesStay(const FeatureNode& feature, const std::vector<BodyRecord>& bodies);

} // namespace spark3d::document
