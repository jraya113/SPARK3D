#pragma once

#include "feature_operations.hpp"
#include "spark3d/generators/gears.hpp"

#include <string>

namespace spark3d::document {

/// Gears, shafts, springs, bearings and bolted joints.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateGenerated(
    const FeatureNode& feature, const FeatureContext& context);

/// Two wheels with a track of links.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateTrack(const FeatureNode& feature, const FeatureContext& context);

/// The bore and hub of the first or second wheel.
[[nodiscard]] generators::GearBody HubOf(const FeatureNode& f, bool second);

/// A size with at most one digit after the point.
[[nodiscard]] std::string Number(double value);

/// Where a generated part stands: upright on a flat face, around the axis of a round face, or free.
[[nodiscard]] kernel::Result<kernel::Plane3> StandingFrameOf(const FeatureNode& f, const FeatureContext& context);

} // namespace spark3d::document
