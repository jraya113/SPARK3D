#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/generators/bearings.hpp"
#include "spark3d/generators/bolts.hpp"
#include "spark3d/generators/gears.hpp"
#include "spark3d/generators/shafts.hpp"
#include "spark3d/generators/springs.hpp"

namespace spark3d::document {

// What the numbers of a feature say about the part that it makes. The values that a feature leaves
// out have the same defaults here as in the model.

[[nodiscard]] generators::GearSpec GearsOf(const FeatureNode& feature);
[[nodiscard]] generators::ShaftSpec ShaftOf(const FeatureNode& feature);
[[nodiscard]] generators::SpringSpec SpringOf(const FeatureNode& feature);

} // namespace spark3d::document
