#pragma once

#include "steps.hpp"

#include <optional>

namespace spark3d::recognition {

/// A wheel in two steps.
struct HubAndArms {
    PrismStep hub;
    PrismStep arms; // One face for each arm
};

/// Takes an outline apart into a round hub and the arms or blades around it, so that one arm and a pattern make the
/// rest. None when it is no such outline. Short teeth, such as those of a gear, stay with the hub.
[[nodiscard]] std::optional<HubAndArms> SplitArms(const PrismStep& step);

} // namespace spark3d::recognition
