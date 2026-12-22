#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Nose cones, body tubes, transitions, fins, motor mounts, launch lugs and loads.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateRocketPart(
    const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
