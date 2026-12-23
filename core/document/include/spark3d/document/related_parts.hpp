#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

// Rules that find bodies and the parts of an assembly. The results are body IDs in the order of
// ListBodies.

/// The other bodies with the same shape and size, and this one.
[[nodiscard]] std::vector<std::string> SameShapeBodies(const ICommandSession& session, std::string_view bodyId);
/// The other bodies with the same volume, and this one.
[[nodiscard]] std::vector<std::string> SameVolumeBodies(const ICommandSession& session, std::string_view bodyId);
/// Every place where the assembly uses the same file or standard part, and this one.
[[nodiscard]] std::vector<std::string> SamePartBodies(const ICommandSession& session, std::string_view bodyId);
/// The parts that a constraint or joint holds to this one, without this one.
[[nodiscard]] std::vector<std::string> JoinedBodies(const ICommandSession& session, std::string_view bodyId);

/// The feature that made a face or an edge, also when later features changed it. `itemId` is the ID of
/// the face or edge. Empty when the feature is not known.
[[nodiscard]] std::string MakerOf(const ICommandSession& session, std::string_view bodyId, std::string_view itemId);

/// The bodies whose longest side lies between these lengths in mm. The side is measured along the
/// axes of the model.
[[nodiscard]] std::vector<std::string> BodiesBySize(const ICommandSession& session, double shortest, double longest);
/// The bodies that come at least this close to a body, in mm, without the body itself. With 0, those
/// that touch it.
[[nodiscard]] std::vector<std::string> BodiesNear(const ICommandSession& session, std::string_view bodyId, double distance);

} // namespace spark3d::document
