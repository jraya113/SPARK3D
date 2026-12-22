#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// The sheet metal part of EvaluateShapeOperation. Private to core/document.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateSheetMetal(
    const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
