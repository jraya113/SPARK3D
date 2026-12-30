#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <string>
#include <string_view>
#include <vector>

/// What an IFC file says about a part, without writing one
namespace spark3d::bim {

/// A property, or an amount such as the area of a wall
struct PartFact {
    std::string set;     // Such as Pset_WallCommon
    std::string name;
    std::string measure; // Its type in IFC, such as IFCBOOLEAN. Empty when it is only a text.
    std::string value;
};

/// Those of the part, and those of its type that the part does not say itself
[[nodiscard]] std::vector<PartFact> FactsOf(const IfcDocument& building, const IfcElement& part, const PartAmounts& amounts);

/// The kind of the part, such as IFCWALL or IFCSLAB.FLOOR
[[nodiscard]] std::string IfcKindOf(const IfcElement& part);
/// False for objects of IFC that are no parts here, such as IFCPROJECT or IFCTASK
[[nodiscard]] bool IsPartKind(std::string_view entity);
/// The ID that the part has in IFC files
[[nodiscard]] std::string IfcIdOf(const std::string& partId);

} // namespace spark3d::bim
