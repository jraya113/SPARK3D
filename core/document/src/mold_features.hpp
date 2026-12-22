#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// The cavity half of a mold around a body, with the core half as a second body.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateMold(const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
