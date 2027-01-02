#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/generators/bolts.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::document {

/// What the user has picked for a fastener: a face or an edge of a body.
struct FastenerPick {
    std::string bodyId;
    std::string itemId;
};

/// The diameter of the round hole that was picked by its wall or by one of its round edges, where the
/// hole is narrowest. Nothing for anything else.
[[nodiscard]] std::optional<double> HoleDiameter(const ICommandSession& session, const FastenerPick& pick);

/// The place in `picks` of one that means the same round hole as `pick`, by its wall or any of its round edges.
[[nodiscard]] std::optional<std::size_t> PickOfSameHole(const ICommandSession& session, const std::vector<FastenerPick>& picks, const FastenerPick& pick);

/// The bolt whose usual hole is nearest to this one. Null when none is close.
[[nodiscard]] const generators::BoltSize* BoltForHole(double diameter);

/// The places on the same body that are like this one: round edges or walls of holes with the same
/// diameter that open on the same level and to the same side. The pick itself is the first.
[[nodiscard]] std::vector<FastenerPick> EqualPlaces(const ICommandSession& session, const FastenerPick& pick);

struct JointsInHoles {
    /// Bolted Joint features for AddFeatures: one for each flat face with heads on it.
    std::vector<FeatureNode> joints;
    int bolts = 0;
    int filled = 0; // Holes that have a screw already, and get no second one
};

/// Bolted joints with the choices of `choices` in all holes that were picked, on any face and any body.
/// The head goes to the round edge that was picked. For the wall of a hole it goes to the face
/// `choices.targetFaceId` if the hole opens there, and otherwise up. The bolts hold the bodies that lie
/// on each other under the heads, or only `choices.toolBodyIds` when there are any. Two picks of one
/// hole count once, and picks that are no holes do not count.
[[nodiscard]] kernel::Result<JointsInHoles> BoltedJointsIn(const ICommandSession& session, const FeatureNode& choices,
                                                           const std::vector<FastenerPick>& picks);

} // namespace spark3d::document
