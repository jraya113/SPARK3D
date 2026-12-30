#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Bringing the plans of several people together: which parts must not meet, what was accepted, and buildings from other files
namespace spark3d::bim {

/// One side of a rule. Without a trade and a kind it is about every part.
struct PartChoice {
    std::optional<IfcDiscipline> trade{};
    std::optional<IfcElementType> kind{};

    [[nodiscard]] bool Takes(const IfcElement& part) const { return (!trade || part.discipline == *trade) && (!kind || part.type == *kind); }
    bool operator==(const PartChoice&) const = default;
};

struct CollisionRule {
    std::string name;
    PartChoice first{};
    PartChoice second{};
    double clearance = 0.0;       // The least room between them, in meters
    bool sameTradeToo = false;    // Otherwise only parts of different trades
    bool isOn = true;

    bool operator==(const CollisionRule&) const = default;
};

/// A collision that is as it should be, such as a pipe in a sleeve that nobody has drawn
struct AcceptedCollision {
    std::string first; // The IDs of the parts, in the order of the alphabet
    std::string second;
    double depth = 0.0; // How deep it was, in meters. Negative for a gap. When it gets worse, it is open again.
    std::string note;
    std::string date;

    bool operator==(const AcceptedCollision&) const = default;
};

/// A building in a file of its own that is shown beside this one, such as the plan of the structural engineer
struct LinkedBuilding {
    std::string id;
    std::string file; // As the document names it
    Vec3 move{};      // In meters, after it was turned
    double degrees = 0.0; // Around the upright axis
    bool isShown = true;

    bool operator==(const LinkedBuilding&) const = default;
};

struct Coordination {
    std::vector<CollisionRule> rules;
    std::vector<AcceptedCollision> accepted;
    std::vector<LinkedBuilding> links;

    bool operator==(const Coordination&) const = default;
};

/// What applies when a document says nothing: no two trades may run through each other.
[[nodiscard]] std::vector<CollisionRule> UsualRules();

/// The record of the document, as JSON
inline constexpr std::string_view kCoordinationRecord = "buildingCoordination";
[[nodiscard]] std::string WriteCoordination(const Coordination& all);
/// What is damaged is left out.
[[nodiscard]] Coordination ReadCoordination(std::string_view text);

struct FoundCollision {
    ClashIssue issue;
    std::string rule;
    double clearance = 0.0; // Of the rule
    double depth = 0.0; // As in AcceptedCollision
    bool isAccepted = false;
    std::string note;
};

/// The collisions by the rules that are on, and which of them are accepted. Parts that are torn down don't meet new ones.
[[nodiscard]] std::vector<FoundCollision> FindCollisions(const IfcDocument& building, const Coordination& by);
/// Takes the collision into the accepted ones, or out of them.
void Accept(Coordination& all, const FoundCollision& found, const std::string& note);
void Reopen(Coordination& all, const FoundCollision& found);

/// Lowers a duct or a pipe of `building` until it is this far below the other part, which may be in a linked building.
/// False when neither can give way, or when it would end under the floor.
[[nodiscard]] bool LeadBelow(IfcDocument& building, const IfcElement& a, const IfcElement& b, double clearance);

/// Adds the parts of a linked building with IDs of their own. They have no forms, so nothing can change them.
void AddLinkedParts(IfcDocument& building, const IfcDocument& linked, const LinkedBuilding& link);
/// True for the ID of such a part
[[nodiscard]] bool IsLinkedPart(std::string_view id);

} // namespace spark3d::bim
