#pragma once

#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/command_session.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace spark3d::document {

// What a constraint or a joint holds on to besides a whole face or edge, and besides a joint origin.

/// A place on an edge.
enum class EdgePoint { Start, Middle, End, Center };

/// The point of an edge, or of one of the edges around a face: "body_1/face/f3#e4:end". The face says which
/// way a joint there looks.
[[nodiscard]] std::string PointOnItem(std::string_view itemId, std::string_view edgeId, EdgePoint point);
/// The face or edge without such a point.
[[nodiscard]] std::string WithoutPoint(std::string_view itemId);

/// A plane, axis or point of the origin of a placed part, or a work feature of it. Those of the assembly
/// have no body and go by their own ID. See ListDatums.
[[nodiscard]] std::string PartDatumId(std::string_view bodyId, std::string_view datumId);
/// The body that a face, an edge, a joint origin or a datum belongs to. Empty for a datum of the assembly.
[[nodiscard]] std::string BodyOfItem(std::string_view itemId);

/// Where it is in the model now, or why it cannot be used.
[[nodiscard]] kernel::Result<assembly::Datum> FindHeldItem(const ICommandSession& session, const std::string& bodyId,
                                                           const std::string& itemId, bool forJoint);

/// The constraint that most likely is meant between two places, as Assemble offers it first.
[[nodiscard]] assembly::ConstraintKind SuggestConstraint(const assembly::Datum& first, const assembly::Datum& second);

/// The Insert that keeps a placed standard part in the hole or on the shaft where it sits now. `itemId` is
/// the round edge or the round face that was picked for it, see SeatOnEdge. Empty for anything else.
[[nodiscard]] std::optional<FeatureNode> HoldOnSeat(const ICommandSession& session, const std::string& itemId,
                                                    const std::string& bodyId);
/// `f` is such an Insert of this part.
[[nodiscard]] bool HoldsOnSeat(const FeatureNode& f, std::string_view bodyId);

} // namespace spark3d::document
