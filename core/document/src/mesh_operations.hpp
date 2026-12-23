#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// Evaluates a MeshEdit.
[[nodiscard]] kernel::Result<FeatureOutcome> ChangeMesh(const FeatureNode& f, const FeatureContext& context);


} // namespace spark3d::document
