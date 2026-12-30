#include "ifc_quantities.hpp"

#include "ifc_classes.hpp"
#include "ifc_values.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::bim {

namespace {

constexpr const char* kLength = "IFCQUANTITYLENGTH";
constexpr const char* kArea = "IFCQUANTITYAREA";
constexpr const char* kVolume = "IFCQUANTITYVOLUME";
constexpr const char* kWeight = "IFCQUANTITYWEIGHT";

/// The longest side of a beam, duct or pipe at any angle
double RunLength(const IfcElement& part) {
    if (part.form && part.form->line.size() == 2) {
        const Vec3& a = part.form->line[0];
        const Vec3& b = part.form->line[1];
        return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
    }
    return std::max({PlanSizeOf(part).length, part.bounds.SizeZ()});
}

} // namespace

PartQuantities QuantitiesOf(const IfcElement& part, const PartAmounts& amounts) {
    const PlanSize plan = PlanSizeOf(part);
    const double high = part.bounds.SizeZ();
    const double volume = amounts.VolumeOf(part);
    const double weight = amounts.MassOf(part);
    PartQuantities out;
    switch (part.type) {
    case IfcElementType::Wall:
        out = {"Qto_WallBaseQuantities", {{"Length", kLength, plan.length}, {"Width", kLength, plan.width}, {"Height", kLength, high}, {"NetVolume", kVolume, volume}}};
        break;
    case IfcElementType::Slab:
        out = {"Qto_SlabBaseQuantities", {{"Width", kLength, part.form ? part.form->height : high}, {"NetArea", kArea, FootprintArea(part)}, {"NetVolume", kVolume, volume}}};
        break;
    case IfcElementType::Column:
        out = {"Qto_ColumnBaseQuantities", {{"Length", kLength, high}, {"NetVolume", kVolume, volume}, {"NetWeight", kWeight, weight}}};
        break;
    case IfcElementType::Beam:
        out = {ClassOf(part) == "IFCMEMBER" ? "Qto_MemberBaseQuantities" : "Qto_BeamBaseQuantities",
               {{"Length", kLength, RunLength(part)}, {"NetVolume", kVolume, volume}, {"NetWeight", kWeight, weight}}};
        break;
    case IfcElementType::Footing:
        out = {ClassOf(part) == "IFCPILE" ? "Qto_PileBaseQuantities" : "Qto_FootingBaseQuantities", {{"NetVolume", kVolume, volume}}};
        break;
    case IfcElementType::Door:
        out = {"Qto_DoorBaseQuantities", {{"Width", kLength, plan.length}, {"Height", kLength, high}, {"Area", kArea, plan.length * high}}};
        break;
    case IfcElementType::Window:
        out = {"Qto_WindowBaseQuantities", {{"Width", kLength, plan.length}, {"Height", kLength, high}, {"Area", kArea, plan.length * high}}};
        break;
    case IfcElementType::Space:
        out = {"Qto_SpaceBaseQuantities", {{"Height", kLength, high}, {"NetFloorArea", kArea, FootprintArea(part)}, {"NetVolume", kVolume, volume}}};
        break;
    case IfcElementType::Ceiling:
        out = {"Qto_CoveringBaseQuantities", {{"Width", kLength, high}, {"NetArea", kArea, FootprintArea(part)}}};
        break;
    case IfcElementType::Railing:
        out = {"Qto_RailingBaseQuantities", {{"Length", kLength, plan.length}}};
        break;
    case IfcElementType::Duct:
        out = {"Qto_DuctSegmentBaseQuantities", {{"Length", kLength, RunLength(part)}, {"GrossWeight", kWeight, weight}}};
        break;
    case IfcElementType::Pipe:
        out = {"Qto_PipeSegmentBaseQuantities", {{"Length", kLength, RunLength(part)}, {"NetWeight", kWeight, weight}}};
        break;
    case IfcElementType::Rebar:
        if (const auto bar = BarOf(part)) {
            out = {"Qto_ReinforcingElementBaseQuantities", {{"Count", "IFCQUANTITYCOUNT", 1.0}, {"Length", kLength, bar->length}, {"Weight", kWeight, weight}}};
        }
        break;
    default:
        break;
    }
    std::erase_if(out.values, [](const auto& each) { return !(each.value > 0.0); });
    return out;
}

PropertyHome FireRatingHome(const PropertyHomes& homes, IfcElementType type) {
    if (const auto all = homes.find(kTypeHomes); all != homes.end()) {
        if (const auto found = all->second.find("FireRating"); found != all->second.end() && !found->second.set.empty()) {
            return found->second;
        }
    }
    std::string kind = KindName(type); // Such as Wall
    std::erase(kind, ' ');
    switch (type) {
    case IfcElementType::Slab: kind = "Slab"; break;
    case IfcElementType::Ceiling: kind = "Covering"; break;
    case IfcElementType::CurtainWall: kind = "CurtainWall"; break;
    case IfcElementType::Space: kind = "Space"; break;
    case IfcElementType::Generic: kind = "BuildingElementProxy"; break;
    default: break;
    }
    return {"Pset_" + kind + "Common", "FireRating", "IFCLABEL"};
}

std::optional<BarSizes> BarOf(const IfcElement& bar) {
    if (bar.type != IfcElementType::Rebar || !bar.form) {
        return std::nullopt;
    }
    BarSizes out;
    out.diameter = bar.form->width;
    out.area = std::numbers::pi * 0.25 * out.diameter * out.diameter;
    const auto& line = bar.form->line;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        out.length += std::hypot(line[i + 1].x - line[i].x, line[i + 1].y - line[i].y, line[i + 1].z - line[i].z);
    }
    return out;
}

void ForgetColors(IfcElement& part) {
    part.color.reset();
    if (part.shape && !part.shape->colors.empty()) {
        ElementMesh mesh = *part.shape;
        mesh.colors.clear();
        part.shape = std::make_shared<const ElementMesh>(std::move(mesh));
    }
}

void DropOutdated(const IfcElement& before, IfcElement& part, const PropertyHomes& homes) {
    if (before.materialName != part.materialName && before.color == part.color) {
        ForgetColors(part);
    }
    const auto isSame = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    const bool hasSizes = isSame(before.bounds.SizeX(), part.bounds.SizeX()) && isSame(before.bounds.SizeY(), part.bounds.SizeY()) && isSame(before.bounds.SizeZ(), part.bounds.SizeZ());
    const auto known = homes.find(ClassOf(part));
    if (hasSizes || known == homes.end()) {
        return;
    }
    std::erase_if(part.properties, [&](const auto& each) {
        const auto home = known->second.find(each.first);
        return home != known->second.end() && IsQuantity(home->second);
    });
}

} // namespace spark3d::bim
