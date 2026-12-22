#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Frames of standard sections, and the parts that finish them: trimmed ends, caps and gussets.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateFrame(const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
