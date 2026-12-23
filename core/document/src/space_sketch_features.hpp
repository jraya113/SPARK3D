#pragma once

#include "feature_operations.hpp"

namespace spark3d::document {

[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateSpaceSketch(const FeatureNode& feature, const FeatureContext& context);

/// A flat or a 3D sketch that a feature uses for its lines. Null when it is not there.
[[nodiscard]] const FeatureNode* FindLines(const std::string& id, const FeatureContext& context);
/// Its lines as one wire. Fails when they branch or do not hang together.
[[nodiscard]] kernel::Result<kernel::Shape> PathOf(const FeatureNode& sketch);
/// All of its lines, one wire for each that hangs together.
[[nodiscard]] kernel::Result<kernel::Shape> LinesAsShape(const FeatureNode& sketch);

} // namespace spark3d::document
