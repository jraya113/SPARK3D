#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/// Several people in one building. Each works in a copy, and now and then their changes are joined with those of the others.
/// What this needs is kept in the building itself, as groups of IFC, so Undo takes it back together with the parts.
namespace spark3d::bim {

/// Where the building is shared, and which version of it this copy last had
struct SharedPlace {
    std::string vault;     // Its ID
    std::int64_t file = 0; // Its ID in the vault
    int version = 0;
    std::string person;    // Who works in this copy

    bool operator==(const SharedPlace&) const = default;
};
[[nodiscard]] std::optional<SharedPlace> SharedPlaceOf(const IfcDocument& building);
/// Nothing ends the sharing.
void SetSharedPlace(IfcDocument& building, const std::optional<SharedPlace>& place);
/// The building as others get it: `forFile` also leaves out who has taken what.
[[nodiscard]] IfcDocument WithoutTeam(IfcDocument building, bool forFile);
/// True for the ObjectType of a group that stays without parts
[[nodiscard]] bool IsTeamPurpose(std::string_view purpose);

/// A level, or parts under a name of their own. One person at a time can take it, and then only they change it.
struct WorkArea {
    std::string id;
    std::string name;
    bool isLevel = false;
    int parts = 0;
    std::string takenBy; // Empty when it is free

    bool operator==(const WorkArea&) const = default;
};
/// The levels from the bottom up, and after them the others
[[nodiscard]] std::vector<WorkArea> WorkAreasOf(const IfcDocument& building);
/// Gives back its ID.
Result<std::string> AddWorkArea(IfcDocument& building, const std::string& name);
/// The parts stay.
Result<bool> RemoveWorkArea(IfcDocument& building, std::string_view id);
/// A part is in one work area at most, or in none with an empty ID. Doors and windows go with their walls.
Result<bool> PutIntoWorkArea(IfcDocument& building, const std::vector<std::string>& parts, std::string_view id);
/// Fails when someone else has it. An empty name gives it back, whoever has it.
Result<bool> TakeWorkArea(IfcDocument& building, const std::string& id, const std::string& person);
/// Why this person may not make this change, in a sentence, or nothing
[[nodiscard]] std::string ProblemOfChange(const IfcDocument& before, const IfcDocument& after, const std::string& person);

/// Whether what the user can change is the same in both. What SPARK3D makes from it, such as joints of walls, does not count.
[[nodiscard]] bool IsSamePart(const IfcElement& a, const IfcElement& b);

/// Both have changed the same thing, each in another way.
struct MergeConflict {
    std::string id; // Of the part, level, type or group
    std::string name;
    std::string what;   // Such as "material"
    std::string mine;   // The value, "changed" or "deleted"
    std::string theirs;

    bool operator==(const MergeConflict&) const = default;
};
struct MergedBuilding {
    IfcDocument building;
    std::vector<MergeConflict> conflicts;
    int received = 0; // Changes that came from the others
    int sent = 0;     // Changes that they do not have yet
};
/// Joins two copies that both came from `base`. Different things, and different values of one part, never disturb each other.
/// In a conflict mine stays, or theirs for the IDs in `takeTheirs`.
[[nodiscard]] MergedBuilding MergeBuildings(const IfcDocument& base, const IfcDocument& mine, const IfcDocument& theirs, const std::set<std::string>& takeTheirs = {});

} // namespace spark3d::bim
