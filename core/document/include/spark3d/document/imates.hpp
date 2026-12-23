#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

// Places on a part with a name that say how it is held in an assembly. Two parts with an iMate of the same name
// and kind connect there by themselves. Zero Qt dependencies.
namespace spark3d::document {

inline constexpr std::string_view kIMatesRecord = "imates";

struct IMate {
    std::string name;
    ConstraintKind kind = ConstraintKind::Mate;
    std::string itemId{}; // A face, an edge or a work feature of the part
    double offset = 0.0;
    double angleDeg = 0.0;
    bool flipped = false;

    bool operator==(const IMate&) const = default;
};

/// The kinds that an iMate can have: those that hold two places.
[[nodiscard]] bool CanBeIMate(ConstraintKind kind);

/// Of a part, from ICommandSession::Records or ComponentPart::records. What cannot be used is left out.
[[nodiscard]] std::vector<IMate> ReadIMates(const std::map<std::string, std::string>& records);
[[nodiscard]] std::vector<IMate> ReadIMates(const ICommandSession& session);
/// Fails when a name is empty or there twice, or when a place is not in the part.
CommandResult WriteIMates(ICommandSession& session, const std::vector<IMate>& all);

/// Holds the parts of an assembly together where their iMates fit and are free. With `bodyId`, only those of
/// this part. Two copies of one part never connect. Returns the names of the iMates that were connected. One that cannot hold is left out.
[[nodiscard]] std::vector<std::string> ConnectIMates(ICommandSession& session, std::string_view bodyId = {});

} // namespace spark3d::document
