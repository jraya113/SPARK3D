#pragma once

#include "feature_operations.hpp"
#include "spark3d/kernel/weld_beads.hpp"

namespace spark3d::document {

/// The feature Weld of EvaluateShapeOperation. Private to core/document.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateWeld(const FeatureNode& feature, const FeatureContext& context);

/// The weld between two parts as they are. `sketch` has the places of spots and seams.
[[nodiscard]] kernel::Result<kernel::GrooveWeld> MakeWeld(const FeatureNode& feature, const kernel::WeldFaces& first, const kernel::WeldFaces& second,
                                                          const FeatureNode* sketch);

} // namespace spark3d::document
