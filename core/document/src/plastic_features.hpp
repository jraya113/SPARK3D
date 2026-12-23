#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Screw bosses, snap fits, lips with grooves, and rests.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluatePlastic(const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
