#pragma once

#include "feature_operations.hpp"
#include "spark3d/document/route_lines.hpp"

namespace spark3d::document {

/// The model as it is before a feature.
[[nodiscard]] RouteSource SourceOf(const FeatureContext& context);

/// Pipes, bent tubes and cable harnesses.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateRoute(const FeatureNode& feature, const FeatureContext& context);

} // namespace spark3d::document
