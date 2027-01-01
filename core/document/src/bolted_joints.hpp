#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Bolts with their washers and nuts through the bodies under them.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateBoltedJoint(const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
