#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace spark3d::bim {

/// How much material the parts of a building really hold. The shape of a duct or a window is solid in the model,
/// but the part is made of thin sheet or panes. Lists, weights, costs and carbon use these amounts.
class PartAmounts {
public:
    explicit PartAmounts(const IfcDocument& document);

    /// In m3. Walls are counted without their doors and windows. Rooms hold no material, their volume is the air.
    [[nodiscard]] double VolumeOf(const IfcElement& element) const;

    /// How much of each material is in the part: of each layer when its type has layers, or else all of it in one
    struct Share {
        std::string material;
        double volume = 0.0; // m3
        double thickness = 0.0; // Of the layer, or 0
    };
    [[nodiscard]] std::vector<Share> SharesOf(const IfcElement& element) const;

    /// In kg, 0 for rooms.
    [[nodiscard]] double MassOf(const IfcElement& element) const;

private:
    std::unordered_map<std::string, std::vector<Aabb3>> openings_; // By the wall that hosts them
    std::unordered_map<std::string, std::vector<TypeLayer>> layers_; // By type
};

/// The area that the part covers, seen from above, in m2.
[[nodiscard]] double FootprintArea(const IfcElement& element);

/// The longest and the shortest side of the part, seen from above, in meters. A slanted wall gives its length and thickness.
struct PlanSize {
    double length = 0.0;
    double width = 0.0;
};
[[nodiscard]] PlanSize PlanSizeOf(const IfcElement& element);

struct MaterialFactors {
    double densityKgM3 = 0.0;
    double carbonPerKg = 0.0; // kg CO2e for each kg
};
/// The density comes from the library of materials when the name is in it, and all else from words in the name.
[[nodiscard]] MaterialFactors FactorsOf(std::string_view materialName);

/// The thickness of the sheet of a duct with this longest side, in meters.
[[nodiscard]] double DuctSheetThickness(double longestSideM);

/// The wall of a pipe with this outer diameter, in meters.
[[nodiscard]] double PipeWallThickness(double outerDiameterM, std::string_view materialName);

/// The area of the steel in a beam or column with an H or I section of these outer sizes, in m2. Taken from
/// the usual European and American rolled sections, and right to about 15 percent.
[[nodiscard]] double SteelSectionArea(double widthM, double depthM);

} // namespace spark3d::bim
