#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Gears, shafts, springs, bearings and bolted joints.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateGenerated(
    const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
