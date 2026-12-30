#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <optional>
#include <string>
#include <vector>

/// The sizes and amounts of parts with the names that IFC has for them, and what other programs gave with their parts
namespace spark3d::bim {

struct PartQuantities {
    std::string set; // Such as Qto_WallBaseQuantities
    struct Value {
        const char* name;
        const char* measure; // Such as IFCQUANTITYAREA
        double value = 0.0;
    };
    std::vector<Value> values;
};
[[nodiscard]] PartQuantities QuantitiesOf(const IfcElement& part, const PartAmounts& amounts);

/// Where IFC has the fire rating of such parts, unless another program had it elsewhere
[[nodiscard]] PropertyHome FireRatingHome(const PropertyHomes& homes, IfcElementType type);

struct BarSizes {
    double diameter = 0.0;
    double area = 0.0;
    double length = 0.0;
};
/// Nothing for a bar that has only a shape
[[nodiscard]] std::optional<BarSizes> BarOf(const IfcElement& bar);

/// The part has the color of its kind again.
void ForgetColors(IfcElement& part);
/// After a change by hand: another material no longer has the color from the other program, and a part with other sizes
/// no longer has the quantities from there.
void DropOutdated(const IfcElement& before, IfcElement& part, const PropertyHomes& homes);

} // namespace spark3d::bim
