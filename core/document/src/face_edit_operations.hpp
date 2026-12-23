#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// An EditFaces feature.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateFaceEdit(const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
