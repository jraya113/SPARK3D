#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// The slots, grills, bends and marks of EvaluateShapeOperation, and the other features that end a
/// part. Private to core/document.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluatePartCommand(const FeatureNode& feature, const FeatureContext& context);

/// The flat bands along every line of a sketch, on its plane.
[[nodiscard]] kernel::Result<kernel::Shape> BandsOf(const FeatureNode& sketch, double width);

/// Joins, cuts or intersects the target body with `tool`, or makes `tool` a body of its own.
[[nodiscard]] kernel::Result<FeatureOutcome> Combine(
    const FeatureNode& f, const FeatureContext& context, const kernel::Result<kernel::Shape>& tool);

} // namespace spark3d::document
