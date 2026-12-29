#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Gears, shafts, springs, bearings and bolted joints.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateGenerated(
    const FeatureNode& feature, const FeatureContext& context);

/// Where a generated part stands: upright on a flat face, around the axis of a round face, or free.
[[nodiscard]] kernel::Result<kernel::Plane3> StandingFrameOf(const FeatureNode& f, const FeatureContext& context);

} // namespace spark3d::document
