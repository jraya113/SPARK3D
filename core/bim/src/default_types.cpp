#include "default_types.hpp"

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
    default: return "Part";
    }
}

std::string Millimeters(double meters) {
    return std::to_string(std::lround(meters * 1000.0));
}

} // namespace

std::string TypeFor(IfcDocument& building, IfcElementType part, const std::string& material, double widthM, double heightM) {
    // Layers of these have one size, all others two.
    const bool layer = part == IfcElementType::Wall || part == IfcElementType::Slab || part == IfcElementType::Roof;
    const std::string size = layer ? Millimeters(widthM) + " mm" : Millimeters(widthM) + " x " + Millimeters(heightM) + " mm";
    const std::string family(NameOf(part));
    const std::string name = size + (material.empty() ? "" : ", " + material);
    const std::string id = family + " " + name;
    if (!building.FindFamilyType(id)) {
        IfcFamilyType type;
        type.typeId = id;
        type.familyName = family;
        type.typeName = name;
        type.category = part;
        type.materialName = material;
        type.defaultWidthOrThicknessM = widthM;
        type.defaultHeightOrDepthM = heightM;
        building.AddFamilyType(type);
    }
    return id;
}

} // namespace spark3d::bim
