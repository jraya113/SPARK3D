#pragma once

#include "spark3d/motion/motion_scene.hpp"

#include <vector>

namespace spark3d::motion {

/// What a constraint holds between bodies that are where it wants them. Nothing for one that a motion cannot follow,
/// such as a symmetry, and for links and sets. `position` is where a joint is now.
[[nodiscard]] std::optional<Hold> HoldOf(const assembly::PartConstraint& constraint, const std::vector<Body>& bodies,
                                         const assembly::JointPosition& position);

/// Takes out what other holds do already, so that forces can be found. A door with two hinges needs only one of
/// them whole. Returns in how many ways the bodies can move.
int RemoveRepeats(std::vector<Hold>& holds, const std::vector<Body>& bodies);

} // namespace spark3d::motion
