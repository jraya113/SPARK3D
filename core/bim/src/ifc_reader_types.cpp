// Storeys, grids, types, materials and layers.
#include "ifc_reader.hpp"

#include "ifc_classes.hpp"
#include "ifc_shapes.hpp"
#include "ifc_text.hpp"
#include "ifc_values.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

double ToNumber(const std::string& text, double instead) {
    double value = 0.0;
    return ReadNumber(text.data(), text.data() + text.size(), value) && std::isfinite(value) ? value : instead;
}

} // namespace

void IfcReader::AddMaterials(int id, std::vector<std::string>& names, int depth) const {
    const auto entity = step_.TypeOf(id);
    if (depth > 5 || !entity.starts_with("IFCMATERIAL")) {
        return;
    }
    const auto values = step_.ValuesOf(id);
    if (entity == "IFCMATERIAL") {
        const std::string name = values.empty() ? "" : values[0].text;
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(name);
        }
        return;
    }
    for (const auto& value : values) {
        AddMaterials(value.id, names, depth + 1);
        for (const auto& item : value.items) {
            AddMaterials(item.id, names, depth + 1);
        }
    }
}

std::string IfcReader::MaterialOf(int object) const {
    std::vector<std::string> names;
    AddMaterials(Find(materialOf_, object), names, 0);
    std::string out;
    for (const auto& name : names) {
        out += (out.empty() ? "" : " + ") + name;
    }
    return out;
}

std::vector<TypeLayer> IfcReader::LayersOf(int object) const {
    int set = Find(materialOf_, object);
    bool isUpward = false;
    if (step_.TypeOf(set) == "IFCMATERIALLAYERSETUSAGE") { // Set, Axis, Direction, Offset
        const auto use = step_.ValuesOf(set);
        isUpward = use.size() > 2 && use[1].text == "AXIS3" && use[2].text == "POSITIVE";
        set = IdAt(use, 0);
    }
    if (step_.TypeOf(set) != "IFCMATERIALLAYERSET") {
        return {};
    }
    std::vector<TypeLayer> out;
    const auto values = step_.ValuesOf(set);
    for (const auto& each : ListAt(values, 0)) {
        const auto layer = step_.ValuesOf(each.id); // Material, Thickness
        const auto material = step_.ValuesOf(IdAt(layer, 0));
        const double thickness = layer.size() > 1 && layer[1].IsNumber() ? layer[1].number * meter_ : 0.0;
        if (layer.size() > 1 && std::isfinite(thickness) && thickness >= 0.0) {
            out.push_back({material.empty() || material[0].text.empty() ? "Air" : material[0].text, thickness}); // A layer without a material is a gap.
        }
    }
    if (isUpward) {
        std::reverse(out.begin(), out.end());
    }
    return out;
}

void IfcReader::ReadLevel(int id) {
    const auto values = step_.ValuesOf(id);
    IfcLevel level;
    level.globalId = NameFor(id, OwnOf(id));
    level.name = values.size() > 2 ? values[2].text : "";
    if (values.size() > 9 && values[9].IsNumber()) {
        level.elevationMeters = values[9].number * meter_;
    } else {
        level.elevationMeters = shapes_.PlacementOf(IdAt(values, 5)).origin.z * meter_;
    }
    names_[id] = level.globalId;
    levels_.insert(id);
    document_.AddLevel(level);
}

void IfcReader::ReadGrid(int id) {
    const auto values = step_.ValuesOf(id);
    const Frame frame = shapes_.PlacementOf(IdAt(values, 5));
    const auto place = [&](const Vec3& p) {
        const Vec3 moved = frame.Point(p);
        return Vec3{moved.x * meter_, moved.y * meter_, moved.z * meter_};
    };
    for (std::size_t direction = 7; direction <= 9; ++direction) {
        for (const auto& axis : ListAt(values, direction)) {
            const auto parts = step_.ValuesOf(axis.id); // Label, Curve
            const auto curve = shapes_.CurveOf(IdAt(parts, 1));
            if (curve.size() >= 2 && !parts[0].text.empty()) {
                document_.AddGridLine({parts[0].text, place(curve.front()), place(curve.back())});
            }
        }
    }
}

std::string_view IfcReader::ObjectOf(std::string_view type) {
    for (const std::string_view end : {"TYPE", "STYLE"}) {
        if (type.ends_with(end)) {
            return type.substr(0, type.size() - end.size());
        }
    }
    return {};
}

bool IfcReader::IsCeiling(int id, std::size_t at) const {
    const auto values = step_.ValuesOf(id);
    return values.size() > at && values[at].text == "CEILING";
}

bool IfcReader::IsType(int id, std::string_view entity) const {
    return usedTypes_.contains(id) || IsKnownEntity(ObjectOf(entity)) || (entity == "IFCCOVERINGTYPE" && IsCeiling(id, 9));
}

void IfcReader::ReadType(int id, std::string_view entity) {
    const auto values = step_.ValuesOf(id);
    std::vector<int> sets;
    for (const auto& set : ListAt(values, 5)) {
        sets.push_back(set.id);
    }
    IfcFamilyType type;
    type.category = entity == "IFCCOVERINGTYPE" && IsCeiling(id, 9) ? IfcElementType::Ceiling : TypeFor(ObjectOf(entity));
    type.ifcClass = TypeClassOf(ObjectOf(entity), entity.ends_with("TYPE") ? values : std::vector<StepValue>{}, type.category);
    Properties own;
    Properties& other = type.properties;
    units_.ReadSets(sets, own, &other, &document_.EditHomes()[kTypeHomes]);
    type.ifcClass = own.contains("Class") ? own["Class"] : type.ifcClass;
    type.typeId = NameFor(id, own);
    const std::string name = values.size() > 2 ? values[2].text : "";
    const auto colon = name.find(':');
    type.familyName = own.contains("Family") ? own["Family"] : name.substr(0, colon);
    type.typeName = own.contains("Type") ? own["Type"] : colon == std::string::npos ? ""
                                                                                    : name.substr(colon + 1);
    type.materialName = own.contains("Material") ? own["Material"] : MaterialOf(id);
    const std::string rating = Take(other, "FireRating");
    type.fireRating = own.contains("FireRating") ? own["FireRating"] : rating;
    other.erase("FireRating"); // It has a field of its own.
    type.defaultWidthOrThicknessM = ToNumber(Take(own, "Width"), 0.0);
    type.defaultHeightOrDepthM = ToNumber(Take(own, "Height"), type.defaultHeightOrDepthM);
    if (HasLayers(type.category)) {
        type.layers = LayersOf(id);
    }
    type.unitCostPerM3 = ToNumber(Take(own, "CostPerM3"), 0.0);
    type.thermalRValue = ToNumber(Take(own, "ThermalRValue"), 0.0);
    if (type.defaultWidthOrThicknessM <= 0.0) {
        type.defaultWidthOrThicknessM = type.layers.empty() ? 0.20 : ThicknessOf(type.layers);
    }
    type.section = SectionFrom(own);
    names_[id] = type.typeId;
    document_.AddFamilyType(type);
}

std::string IfcReader::TypeWith(const IfcElement& element, std::vector<TypeLayer> layers) {
    std::string key = std::to_string(static_cast<int>(element.type));
    for (const auto& layer : layers) {
        key += "|" + layer.material + "|" + StepReal(layer.thickness);
    }
    auto& id = madeTypes_[key];
    if (id.empty()) {
        IfcFamilyType type;
        const std::string kind = KindName(element.type);
        for (int i = static_cast<int>(madeTypes_.size()); id.empty() || !taken_.insert(id).second; ++i) {
            id = kind + "_Layers_" + std::to_string(i);
        }
        type.typeId = id;
        type.familyName = kind;
        type.typeName = std::to_string(std::lround(ThicknessOf(layers) * 1000.0)) + " mm, " + bim::MaterialOf(layers);
        type.category = element.type;
        SetLayers(type, std::move(layers));
        document_.AddFamilyType(type);
    }
    return id;
}

void IfcReader::GiveLayers(IfcElement& element, std::vector<TypeLayer> layers) {
    if (element.familyTypeId.empty() && !layers.empty()) {
        element.familyTypeId = TypeWith(element, std::move(layers));
        return;
    }
    if (layers.empty() || !layeredTypes_.insert(element.familyTypeId).second) {
        return;
    }
    if (auto type = document_.FindFamilyType(element.familyTypeId); type && type->layers.empty() && type->category == element.type) {
        SetLayers(*type, std::move(layers));
        document_.UpdateFamilyType(*type, false);
    }
}

} // namespace spark3d::bim
