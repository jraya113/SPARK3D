#pragma once

#include "target_bodies.hpp"

namespace spark3d::document {

/// Builds the features that EvaluateShapeOperation does not know: basic bodies, booleans, rounded and
/// beveled edges, and changed faces. Private to core/document.
[[nodiscard]] CommandResult EvaluateBasicFeature(const FeatureNode& f, TargetBodies& targets);

} // namespace spark3d::document
