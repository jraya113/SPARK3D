#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Evaluates a Lattice, a FacePattern or a ConnectFaces.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateLightweight(const FeatureNode& f, const FeatureContext& context);

} // namespace spark3d::document
