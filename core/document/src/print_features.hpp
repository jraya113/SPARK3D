#pragma once

#include "feature_operations.hpp"

#include <string_view>
#include <vector>

namespace spark3d::document {

/// Teardrop holes, grips, windows, joints and other features for parts that come out of a 3D printer.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluatePrint(const FeatureNode& feature, const FeatureContext& context);

/// The parameters of these features. Empty for all others.
[[nodiscard]] const std::vector<std::string_view>& PrintFeatureParameters(FeatureType type);

} // namespace spark3d::document
