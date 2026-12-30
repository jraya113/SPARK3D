#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

/// What buildings from other programs have beside their parts, so that it is still there when they are saved again
namespace spark3d::bim {

struct PartColor {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    std::uint8_t opacity = 255;

    auto operator<=>(const PartColor&) const = default;
};

/// The color of the triangles from this one to the next run
struct ColorRun {
    std::uint32_t first = 0;
    PartColor color{};

    bool operator==(const ColorRun&) const = default;
};

/// Parts that belong together, such as the ducts of one fan. Each part knows the systems that it is in.
struct BuildingSystem {
    std::string id;
    std::string name;
    std::string kind; // Such as IFCSYSTEM, IFCZONE or IFCDISTRIBUTIONSYSTEM.VENTILATION
    std::string purpose{}; // Its ObjectType in IFC. Design options have one of their own, see design_options.hpp.

    bool operator==(const BuildingSystem&) const = default;
};

/// Where a property comes from
struct PropertyHome {
    std::string set;     // Such as Pset_WallCommon
    std::string name;    // In that set
    std::string measure; // Its type in IFC, such as IFCBOOLEAN, or IFCQUANTITYAREA for a quantity

    bool operator==(const PropertyHome&) const = default;
};
/// First by the kind of part, such as IFCWALL, then by the name that the property has in SPARK3D
using PropertyHomes = std::map<std::string, std::map<std::string, PropertyHome>>;
inline constexpr const char* kTypeHomes = "TYPE"; // The types of all kinds share these.

} // namespace spark3d::bim
