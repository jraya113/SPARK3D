#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

/// Different solutions for a place in a building, such as two plans of a kitchen. The options of one place are a set, and
/// only one of them is built. In IFC an option is a group of its parts.
namespace spark3d::bim {

struct DesignOption {
    std::string id;
    std::string set;  // Such as Kitchen
    std::string name; // Such as With island
    bool isMain = false; // The one that counts in drawings, lists and files

    bool operator==(const DesignOption&) const = default;
};

/// The options that are looked at now, by the name of their set. A set that is not named shows its main option.
using ChosenOptions = std::map<std::string, std::string>;

/// True for the ObjectType of a group that is a design option
[[nodiscard]] bool IsOptionPurpose(std::string_view purpose);

[[nodiscard]] std::vector<DesignOption> DesignOptionsOf(const IfcDocument& building);
/// The option that the part belongs to, or an empty text for the parts that are always there
[[nodiscard]] std::string OptionOf(const IfcDocument& building, const IfcElement& part);

/// Gives back its ID. The first option of a set is its main one.
Result<std::string> AddDesignOption(IfcDocument& building, const std::string& set, const std::string& name);
/// Makes it the main one of its set.
Result<bool> MakeMainOption(IfcDocument& building, std::string_view id);
/// Deletes the option with its parts. When it was the main one, the next of its set takes its place.
Result<bool> RemoveDesignOption(IfcDocument& building, std::string_view id);
/// Parts are in one option only, or always there with an empty ID. Doors and windows go with their walls.
Result<bool> PutIntoOption(IfcDocument& building, const std::vector<std::string>& parts, std::string_view id);

/// The building without the parts of all options that are not chosen
[[nodiscard]] IfcDocument WithOptions(const IfcDocument& building, const ChosenOptions& chosen = {});
/// True when WithOptions leaves parts out
[[nodiscard]] bool HasOtherOptions(const IfcDocument& building);

} // namespace spark3d::bim
