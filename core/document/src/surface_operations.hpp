#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// The surface part of EvaluateShapeOperation. Private to core/document.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateSurface(const FeatureNode& feature, const FeatureContext& context);

/// The plane that a feature uses: a flat face, a work plane or a standard plane.
[[nodiscard]] kernel::Result<kernel::Plane3> ToolPlane(
    const FeatureNode& f, const FeatureContext& context, StandardPlane fallback);

} // namespace spark3d::document
