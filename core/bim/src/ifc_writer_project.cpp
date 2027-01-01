// The project, its storeys and types, and what is written about many parts at once.
#include "ifc_writer.hpp"

#include "ifc_classes.hpp"
#include "ifc_file.hpp"
#include "ifc_quantities.hpp"
#include "ifc_text.hpp"
#include "ifc_values.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::bim {

std::vector<int> IfcWriter::WriteUnits() {
    std::vector<int> units;
    std::map<std::string_view, int> simple;
    for (const auto& unit : WrittenUnits()) {
        if (!unit.name.empty()) {
            const std::string prefix = unit.prefix.empty() ? "$" : "." + std::string(unit.prefix) + ".";
            units.push_back(Add("IFCSIUNIT", "*,." + std::string(unit.kind) + ".," + prefix + ",." + std::string(unit.name) + "."));
            simple[unit.name] = units.back();
        }
    }
    simple["KELVIN"] = Add("IFCSIUNIT", "*,.THERMODYNAMICTEMPERATUREUNIT.,$,.KELVIN.");
    for (const auto& unit : WrittenUnits()) {
        std::vector<int> parts;
        for (const auto& part : unit.parts) {
            if (part.exponent != 0) {
                parts.push_back(Add("IFCDERIVEDUNITELEMENT", Ref(simple.at(part.name)) + "," + std::to_string(part.exponent)));
            }
        }
        if (!parts.empty()) {
            units.push_back(Add("IFCDERIVEDUNIT", Refs(parts) + ",." + std::string(unit.kind) + ".,$"));
        }
    }
    return units;
}

std::string IfcWriter::Angle(double degrees) {
    long long rest = std::llround(degrees * 3600.0 * 1e6);
    std::string out;
    for (const long long unit : {3600000000LL, 60000000LL, 1000000LL, 1LL}) {
        out += (out.empty() ? "(" : ",") + std::to_string(rest / unit);
        rest %= unit;
    }
    return out + ")";
}

void IfcWriter::WriteProject() {
    const int assigned = Add("IFCUNITASSIGNMENT", Refs(WriteUnits()));
    const int axes = Add("IFCAXIS2PLACEMENT3D", Ref(Point({})) + ",$,$");
    const auto& place = document_->Site();
    std::string north = "$";
    if (place && place->north != 0.0) {
        const double turn = place->north * std::numbers::pi / 180.0;
        north = Ref(Add("IFCDIRECTION", "(" + StepReal(std::sin(turn)) + "," + StepReal(std::cos(turn)) + ")"));
    }
    context_ = Add("IFCGEOMETRICREPRESENTATIONCONTEXT", "$,'Model',3,1.E-05," + Ref(axes) + "," + north);
    body_ = Add("IFCGEOMETRICREPRESENTATIONSUBCONTEXT", "'Body','Model',*,*,*,*," + Ref(context_) + ",$,.MODEL_VIEW.,$");
    up_ = Add("IFCDIRECTION", "(0.,0.,1.)");

    const std::string& name = document_->ProjectName();
    const int project = Add("IFCPROJECT", Root("project", name, name) + ",$,$,$," + Refs({context_}) + "," + Ref(assigned));
    const int sitePlacement = Placement(0, {});
    const int site = Add("IFCSITE", Root("site", name, "Site") + ",$," + Ref(sitePlacement) + ",$,$,.ELEMENT.," + (place ? Angle(place->latitude) + "," + Angle(place->longitude) : "$,$") + ",$,$,$");
    building_.placement = Placement(sitePlacement, {});
    building_.step = Add("IFCBUILDING", Root("building", name, name) + ",$," + Ref(building_.placement) + ",$,$,.ELEMENT.,$,$,$");
    Relation("IFCRELAGGREGATES", project, Ref(project) + "," + Refs({site}));
    Relation("IFCRELAGGREGATES", site, Ref(site) + "," + Refs({building_.step}));

    std::vector<int> storeys;
    for (const auto& level : document_->Levels()) {
        Written written;
        written.elevation = level.elevationMeters;
        written.placement = Placement(building_.placement, {0.0, 0.0, level.elevationMeters});
        written.step = Add("IFCBUILDINGSTOREY", Root("level", level.globalId, level.name) + ",$," + Ref(written.placement) +
                                                    ",$,$,.ELEMENT.," + StepReal(level.elevationMeters));
        storeys.push_back(written.step);
        AddOwn(written.step, level.globalId, {});
        levels_.emplace(level.globalId, written);
    }
    if (!storeys.empty()) {
        Relation("IFCRELAGGREGATES", building_.step, Ref(building_.step) + "," + Refs(storeys));
    }
}

int IfcWriter::PropertySet(const std::string& name, int owner, const std::map<std::string, std::string>& properties) {
    std::vector<int> ids;
    for (const auto& [key, value] : properties) {
        if (!key.empty() && !value.empty()) {
            ids.push_back(Add("IFCPROPERTYSINGLEVALUE", StepText(key) + ",$,IFCTEXT(" + StepText(value) + "),$"));
        }
    }
    return ids.empty() ? 0 : Add("IFCPROPERTYSET", Root(name, std::to_string(owner), name) + "," + Refs(ids));
}

void IfcWriter::AddProperties(int owner, const std::string& name, const std::map<std::string, std::string>& properties) {
    if (const int set = PropertySet(name, owner, properties); set != 0) {
        Relation("IFCRELDEFINESBYPROPERTIES", set, Refs({owner}) + "," + Ref(set));
    }
}

std::vector<int> IfcWriter::SortedSets(int owner, const std::map<std::string, std::string>& properties, const std::string& entity) {
    const auto homes = homes_.find(entity);
    std::map<std::string, std::string> others;
    std::map<std::pair<std::string, bool>, std::vector<int>> sets; // By their name, and whether they hold quantities
    for (const auto& [key, value] : properties) {
        const auto* home = homes == homes_.end() ? nullptr : FindHome(homes->second, key);
        if (!home || home->set.empty()) {
            others.emplace(key, value);
        } else if (const auto written = WriteProperty(*home, value); !written.entity.empty() && !value.empty()) {
            sets[{home->set, IsQuantity(*home)}].push_back(Add(written.entity.c_str(), written.values));
        }
    }
    std::vector<int> out;
    for (const auto& [set, ids] : sets) {
        const std::string root = Root(set.first + (set.second ? "#" : ""), std::to_string(owner), set.first);
        out.push_back(set.second ? Add("IFCELEMENTQUANTITY", root + ",$," + Refs(ids)) : Add("IFCPROPERTYSET", root + "," + Refs(ids)));
    }
    if (const int set = PropertySet(kPropertiesSet, owner, others); set != 0) {
        out.push_back(set);
    }
    return out;
}

const PropertyHome* IfcWriter::FindHome(const std::map<std::string, PropertyHome>& homes, const std::string& key) {
    const auto found = homes.find(key);
    return found == homes.end() ? nullptr : &found->second;
}

void IfcWriter::AddQuantities(int owner, const IfcElement& element) {
    const auto homes = homes_.find(ClassOf(element));
    const bool hasForeign = homes != homes_.end() && std::any_of(element.properties.begin(), element.properties.end(), [&](const auto& each) {
                                const auto* home = FindHome(homes->second, each.first);
                                return home && IsQuantity(*home);
                            });
    if (hasForeign || !amounts_) {
        return;
    }
    const auto quantities = QuantitiesOf(element, *amounts_);
    std::vector<int> ids;
    for (const auto& each : quantities.values) {
        const auto written = WriteProperty({quantities.set, each.name, each.measure}, StepReal(each.value));
        ids.push_back(Add(written.entity.c_str(), written.values));
    }
    if (!ids.empty()) {
        const int set = Add("IFCELEMENTQUANTITY", Root("quantities", std::to_string(owner), quantities.set) + ",'" + kOwnMethod + "'," + Refs(ids));
        Relation("IFCRELDEFINESBYPROPERTIES", set, Refs({owner}) + "," + Ref(set));
    }
}

void IfcWriter::AddOwn(int owner, const std::string& id, std::map<std::string, std::string> properties) {
    if (!IsIfcId(id)) {
        properties["Id"] = id;
    }
    AddProperties(owner, kOwnSet, properties);
}

void IfcWriter::WriteType(const IfcFamilyType& type, TypeBlock& block) {
    std::map<std::string, std::string> own{{"Family", type.familyName},
                                           {"Type", type.typeName},
                                           {"Material", type.materialName},
                                           {"FireRating", type.fireRating},
                                           {"Width", StepReal(type.defaultWidthOrThicknessM)},
                                           {"Height", StepReal(type.defaultHeightOrDepthM)},
                                           {"CostPerM3", StepReal(type.unitCostPerM3)},
                                           {"ThermalRValue", StepReal(type.thermalRValue)}};
    if (!IsIfcId(type.typeId)) {
        own["Id"] = type.typeId;
    }
    own.merge(TextOf(type.section));
    const auto known = type.ifcClass.empty() || TypeFor(EntityOf(type.ifcClass)) != type.category ? std::nullopt : bim::AfterTypeName(type.ifcClass);
    if (!type.ifcClass.empty() && !known) {
        own["Class"] = type.ifcClass;
    }
    std::vector<int> sets = SortedSets(last_ + 1, type.properties, kTypeHomes);
    if (hasQuantities_ && !type.fireRating.empty()) { // For other programs
        const auto home = FireRatingHome(homes_, type.category);
        const auto value = WriteProperty(home, type.fireRating);
        sets.push_back(Add("IFCPROPERTYSET", Root(home.set + "!", type.typeId, home.set) + "," + Refs({Add(value.entity.c_str(), value.values)})));
    }
    sets.insert(sets.begin(), PropertySet(kOwnSet, last_ + 1, own));
    std::string name = type.familyName + (type.typeName.empty() ? "" : ":" + type.typeName);
    name = name.empty() ? type.typeId : name;
    const std::string start = Root("type", type.typeId, name.empty() ? "Type" : name) + ",$," + Refs(sets) + ",$,$,$";
    const std::string entity = (known ? std::string(EntityOf(type.ifcClass)) : ToIfcEntityName(type.category)) + "TYPE";
    block.step = Add(entity.c_str(), start + (known ? *known : AfterTypeName(type.category)));
}

std::string IfcWriter::AfterTypeName(IfcElementType category) {
    switch (category) {
    case IfcElementType::Ceiling:
        return ",.CEILING.";
    case IfcElementType::Door:
    case IfcElementType::Window:
        return ",.NOTDEFINED.,.NOTDEFINED.,$,$";
    case IfcElementType::Space:
        return ",.NOTDEFINED.,$";
    case IfcElementType::Rebar:
        return ",.NOTDEFINED.,$,$,$,$,$,$";
    default:
        return ",.NOTDEFINED.";
    }
}

void IfcWriter::WriteGrid() {
    if (document_->GridLines().empty()) {
        return;
    }
    std::vector<int> curves;
    std::array<std::vector<int>, 2> axes; // Along y, and along x
    const auto add = [&](const std::string& label, const Vec3& from, const Vec3& to) {
        const auto point = [&](const Vec3& p) { return Add("IFCCARTESIANPOINT", "(" + StepReal(p.x) + "," + StepReal(p.y) + ")"); };
        const int start = point(from);
        curves.push_back(Add("IFCPOLYLINE", Refs({start, point(to)})));
        const bool alongX = std::abs(to.x - from.x) > std::abs(to.y - from.y);
        axes[alongX ? 1 : 0].push_back(Add("IFCGRIDAXIS", OptionalText(label) + "," + Ref(curves.back()) + ",.T."));
    };
    for (const auto& line : document_->GridLines()) {
        add(line.label, line.start, line.end);
    }
    // IFC wants both directions. The line that is added for it has no name, and is not read again.
    const Vec3 at = document_->GridLines().front().start;
    if (axes[0].empty()) {
        add("", at, {at.x, at.y + 1.0, at.z});
    } else if (axes[1].empty()) {
        add("", at, {at.x + 1.0, at.y, at.z});
    }
    const int set = Add("IFCGEOMETRICCURVESET", Refs(curves));
    const int lines = Add("IFCSHAPEREPRESENTATION", Ref(context_) + ",'FootPrint','GeometricCurveSet'," + Refs({set}));
    const int shape = Add("IFCPRODUCTDEFINITIONSHAPE", "$,$," + Refs({lines}));
    const int placement = Placement(building_.placement, {0.0, 0.0, at.z});
    inside_[building_.step].push_back(Add("IFCGRID", Root("grid", "", "Grid") + ",$," + Ref(placement) + "," + Ref(shape) + "," +
                                                         Refs(axes[0]) + "," + Refs(axes[1]) + ",$,$"));
}

void IfcWriter::WriteSystems() {
    for (const auto& system : document_->Systems()) {
        const auto found = systems_.find(system.id);
        const bool isEmpty = found == systems_.end() || found->second.members.empty();
        if (isEmpty && !IsOptionPurpose(system.purpose) && !IsTeamPurpose(system.purpose)) {
            continue;
        }
        const std::string entity(EntityOf(system.kind));
        const std::string purpose = system.purpose.empty() ? "$" : StepText(system.purpose);
        const int step = Add(entity.c_str(), Root("system", system.id, system.name) + "," + purpose + AfterGroupName(system.kind));
        AddOwn(step, system.id, {});
        if (isEmpty) {
            continue;
        }
        const auto& [place, members] = found->second;
        if (assemblies_.contains(system.id)) {
            inside_[place].push_back(step);
            Relation("IFCRELAGGREGATES", step, Ref(step) + "," + Refs(members));
            continue;
        }
        Relation("IFCRELASSIGNSTOGROUP", step, Refs(members) + ",$," + Ref(step));
        if (entity != "IFCGROUP" && entity != "IFCZONE") {
            Relation("IFCRELSERVICESBUILDINGS", step, Ref(step) + "," + Refs({building_.step}));
        }
    }
}

std::string IfcWriter::CategoryOf(const std::string& material) const {
    const auto& all = document_->MaterialCategories();
    const auto found = all.find(material);
    return found == all.end() ? "$" : StepText(found->second);
}

int IfcWriter::MaterialStep(const std::string& name) {
    const auto found = materialSteps_.find(name);
    return found != materialSteps_.end() ? found->second : materialSteps_[name] = Add("IFCMATERIAL", StepText(name) + ",$," + CategoryOf(name));
}

void IfcWriter::WriteRelations() {
    for (const auto& [place, steps] : inside_) {
        Relation("IFCRELCONTAINEDINSPATIALSTRUCTURE", place, Refs(steps) + "," + Ref(place));
    }
    for (const auto& [place, steps] : spaces_) {
        Relation("IFCRELAGGREGATES", place, Ref(place) + "," + Refs(steps));
    }
    for (const auto& [type, steps] : ofType_) {
        Relation("IFCRELDEFINESBYTYPE", type, Refs(steps) + "," + Ref(type));
    }
    for (const auto& [type, use] : layered_) {
        std::vector<int> layers;
        for (const auto& layer : use.first) {
            layers.push_back(Add("IFCMATERIALLAYER", Ref(MaterialStep(layer.material)) + "," + StepReal(layer.thickness) + ",$,$,$,$,$"));
        }
        const int set = Add("IFCMATERIALLAYERSET", Refs(layers) + ",$,$");
        auto steps = use.second;
        steps.insert(steps.begin(), type);
        Relation("IFCRELASSOCIATESMATERIAL", set, Refs(steps) + "," + Ref(set));
    }
    for (const auto& [name, steps] : materials_) {
        const int material = MaterialStep(name);
        Relation("IFCRELASSOCIATESMATERIAL", material, Refs(steps) + "," + Ref(material));
    }
}

} // namespace spark3d::bim
