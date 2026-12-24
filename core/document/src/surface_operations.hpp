#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

/// The surface part of EvaluateShapeOperation. Private to core/document.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateSurface(const FeatureNode& feature, const FeatureContext& context);

/// The face of a FittedSurface.
[[nodiscard]] kernel::Result<kernel::Shape> ShapeOfFitted(const FeatureNode& f);

/// The plane that a feature uses: a flat face, a work plane or a standard plane.
/// The axis that a feature turns around: a round face, a work axis or a standard axis.
[[nodiscard]] kernel::Result<kernel::Axis3> TurnAxis(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] kernel::Result<kernel::Plane3> ToolPlane(
    const FeatureNode& f, const FeatureContext& context, StandardPlane fallback);

/// The closed outline of a sketch as a solid that goes straight through all of `body`, in both directions.
[[nodiscard]] kernel::Result<kernel::Shape> ThroughOutline(const FeatureNode& sketch, const kernel::Shape& body);

/// Makes the body of a CompositeLayup.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateLayup(const FeatureNode& f, const FeatureContext& context);

} // namespace spark3d::document
