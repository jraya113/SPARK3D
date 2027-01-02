#pragma once

#include "spark3d/mbd/part_features.hpp"

#include <vector>

// Between which faces or edges the depths of a hole are measured. Files of other programs have them as distances.
namespace spark3d::mbd {

/// Where a hole starts and where something of it ends. Empty when the part has no such place, as where a hole starts on a round face.
struct HoleSpan {
    std::vector<kernel::Shape> from; // The flat face that the hole is in, or its edge there
    std::vector<kernel::Shape> to;   // The flat bottom, or the edge where the wall ends above the tip of a drill
};

/// `wall` is the narrowest wall of the hole, as for PartFeatures::HoleAt.
[[nodiscard]] HoleSpan DepthOfHole(const Reference& wall, const PartFeatures& part);
[[nodiscard]] HoleSpan DepthOfBore(const Reference& wall, const PartFeatures& part);
/// The edges where a countersink is widest
[[nodiscard]] std::vector<kernel::Shape> RimOfSink(const Reference& wall, const PartFeatures& part);

/// Adds what is not there yet. Two holes can be in the same flat face.
void AddItems(std::vector<kernel::Shape>& to, const std::vector<kernel::Shape>& more);

} // namespace spark3d::mbd
