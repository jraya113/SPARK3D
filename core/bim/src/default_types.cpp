#include "default_types.hpp"

#include "spark3d/bim/building_types.hpp"

#include <cmath>
#include <string_view>

namespace spark3d::bim {

namespace {

std::string_view NameOf(IfcElementType part) {
    using enum IfcElementType;
    switch (part) {
    case Wall: return "Wall";
    case Slab: return "Floor";
    case Column: return "Column";
    case Beam: return "Beam";
    case Footing: return "Footing";
    case Door: return "Door";
    case Window: return "Window";
    case Roof: return "Roof";
    case Stair: return "Stair";
    case Duct: return "Duct";
    case Pipe: return "Pipe";
    case Ceiling: return "Ceiling";
    default: return "Part";
    }
}

std::string Millimeters(double meters) {
    return std::to_string(std::lround(meters * 1000.0));
}

} // namespace

std::string TypeFor(IfcDocument& building, IfcElementType part, const std::string& material, double widthM, double heightM, const SteelSection& section) {
    // Layers of these have one size, all others two.
    const bool layer = HasLayers(part);
    const std::string size = !section.name.empty() ? section.name : layer ? Millimeters(widthM) + " mm" : Millimeters(widthM) + " x " + Millimeters(heightM) + " mm";
    const std::string family(NameOf(part));
    const std::string name = size + (material.empty() ? "" : ", " + material);
    std::string id = family + " " + name;
    // The user may have changed the type that was made for these sizes. Then the part gets another one.
    const auto fits = [&](const IfcFamilyType& type) {
        const bool sameSize = std::abs(type.defaultWidthOrThicknessM - widthM) < 5e-4 && (layer || std::abs(type.defaultHeightOrDepthM - heightM) < 5e-4);
        return type.layers.empty() && type.materialName == material && sameSize && type.section == section;
    };
    const std::string first = id;
    auto known = building.FindFamilyType(id);
    for (int i = 2; known && !fits(*known); ++i) {
        id = first + " (" + std::to_string(i) + ")";
        known = building.FindFamilyType(id);
    }
    if (!known) {
        IfcFamilyType type;
        type.typeId = id;
        type.familyName = family;
        type.typeName = name;
        type.category = part;
        type.materialName = material;
        type.defaultWidthOrThicknessM = widthM;
        type.defaultHeightOrDepthM = heightM;
        type.section = section;
        building.AddFamilyType(type);
    }
    return id;
}

} // namespace spark3d::bim
