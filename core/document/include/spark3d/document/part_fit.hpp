#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <vector>

// Suggestions for an assembly: how parts could be held where they are, and where a part could go.
namespace spark3d::document {

/// Constraints that hold the placed parts as they lie now: round faces on one axis, faces on each other, and
/// level faces. Each takes away some freedom that is left, so none is there twice. With `bodyId`, only those of
/// this part. They are for AddFeatures, in this order.
[[nodiscard]] std::vector<FeatureNode> SuggestConstraints(const ICommandSession& session, const std::string& bodyId = {}, int most = 60);

/// A place where the holes or pins of a part line up with those of the others.
struct FittingPlace {
    ComponentPlace place;
    int matches = 0; // Holes and pins that line up
};
/// The best ones first. Leaves out places where the part would run into another one.
[[nodiscard]] std::vector<FittingPlace> FindFittingPlaces(const ICommandSession& session, const std::string& bodyId, int most = 8);

} // namespace spark3d::document
