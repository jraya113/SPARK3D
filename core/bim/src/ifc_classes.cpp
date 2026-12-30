#include "ifc_classes.hpp"

#include "step_file.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <vector>

namespace spark3d::bim {

namespace {

/// How many values an object has in front of its predefined kind and behind it. -1 in front: it has no such kind.
struct Entity {
    std::string_view name;
    int before = 0;
    int after = 0;
    int typeAfter = 0; // Behind the predefined kind of its type. -1: IFC4 has no type for it
};

/// IFC4 with its second addendum. Kinds with sizes of their own that SPARK3D does not keep are left out.
constexpr std::array kEntities{
    Entity{"IFCACTUATOR"},
    Entity{"IFCAIRTERMINAL"},
    Entity{"IFCAIRTERMINALBOX"},
    Entity{"IFCAIRTOAIRHEATRECOVERY"},
    Entity{"IFCALARM"},
    Entity{"IFCAUDIOVISUALAPPLIANCE"},
    Entity{"IFCBEAM"},
    Entity{"IFCBOILER"},
    Entity{"IFCBUILDINGELEMENTPART"},
    Entity{"IFCBUILDINGELEMENTPROXY"},
    Entity{"IFCBURNER"},
    Entity{"IFCCABLECARRIERFITTING"},
    Entity{"IFCCABLECARRIERSEGMENT"},
    Entity{"IFCCABLEFITTING"},
    Entity{"IFCCABLESEGMENT"},
    Entity{"IFCCHILLER"},
    Entity{"IFCCHIMNEY"},
    Entity{"IFCCIVILELEMENT", -1, 0, -1},
    Entity{"IFCCOIL"},
    Entity{"IFCCOLUMN"},
    Entity{"IFCCOMMUNICATIONSAPPLIANCE"},
    Entity{"IFCCOMPRESSOR"},
    Entity{"IFCCONDENSER"},
    Entity{"IFCCONTROLLER"},
    Entity{"IFCCOOLEDBEAM"},
    Entity{"IFCCOOLINGTOWER"},
    Entity{"IFCCOVERING"},
    Entity{"IFCCURTAINWALL"},
    Entity{"IFCDAMPER"},
    Entity{"IFCDISCRETEACCESSORY"},
    Entity{"IFCDISTRIBUTIONCHAMBERELEMENT"},
    Entity{"IFCDISTRIBUTIONCONTROLELEMENT", -1, 0, -1},
    Entity{"IFCDISTRIBUTIONELEMENT", -1, 0, -1},
    Entity{"IFCDISTRIBUTIONFLOWELEMENT", -1, 0, -1},
    Entity{"IFCDOOR", 2, 2, 3},
    Entity{"IFCDUCTFITTING"},
    Entity{"IFCDUCTSEGMENT"},
    Entity{"IFCDUCTSILENCER"},
    Entity{"IFCELECTRICAPPLIANCE"},
    Entity{"IFCELECTRICDISTRIBUTIONBOARD"},
    Entity{"IFCELECTRICFLOWSTORAGEDEVICE"},
    Entity{"IFCELECTRICGENERATOR"},
    Entity{"IFCELECTRICMOTOR"},
    Entity{"IFCELECTRICTIMECONTROL"},
    Entity{"IFCELEMENTASSEMBLY", 1, 0, 0},
    Entity{"IFCENERGYCONVERSIONDEVICE", -1, 0, -1},
    Entity{"IFCENGINE"},
    Entity{"IFCEVAPORATIVECOOLER"},
    Entity{"IFCEVAPORATOR"},
    Entity{"IFCFAN"},
    Entity{"IFCFASTENER"},
    Entity{"IFCFILTER"},
    Entity{"IFCFIRESUPPRESSIONTERMINAL"},
    Entity{"IFCFLOWCONTROLLER", -1, 0, -1},
    Entity{"IFCFLOWFITTING", -1, 0, -1},
    Entity{"IFCFLOWINSTRUMENT"},
    Entity{"IFCFLOWMETER"},
    Entity{"IFCFLOWMOVINGDEVICE", -1, 0, -1},
    Entity{"IFCFLOWSEGMENT", -1, 0, -1},
    Entity{"IFCFLOWSTORAGEDEVICE", -1, 0, -1},
    Entity{"IFCFLOWTERMINAL", -1, 0, -1},
    Entity{"IFCFLOWTREATMENTDEVICE", -1, 0, -1},
    Entity{"IFCFOOTING"},
    Entity{"IFCFURNISHINGELEMENT", -1, 0, -1},
    Entity{"IFCFURNITURE"},
    Entity{"IFCGEOGRAPHICELEMENT"},
    Entity{"IFCHEATEXCHANGER"},
    Entity{"IFCHUMIDIFIER"},
    Entity{"IFCINTERCEPTOR"},
    Entity{"IFCJUNCTIONBOX"},
    Entity{"IFCLAMP"},
    Entity{"IFCLIGHTFIXTURE"},
    Entity{"IFCMECHANICALFASTENER", 2, 0, -1},
    Entity{"IFCMEDICALDEVICE"},
    Entity{"IFCMEMBER"},
    Entity{"IFCMOTORCONNECTION"},
    Entity{"IFCOUTLET"},
    Entity{"IFCPILE", 0, 1, 0},
    Entity{"IFCPIPEFITTING"},
    Entity{"IFCPIPESEGMENT"},
    Entity{"IFCPLATE"},
    Entity{"IFCPROTECTIVEDEVICE"},
    Entity{"IFCPROTECTIVEDEVICETRIPPINGUNIT"},
    Entity{"IFCPUMP"},
    Entity{"IFCRAILING"},
    Entity{"IFCRAMP"},
    Entity{"IFCRAMPFLIGHT"},
    Entity{"IFCREINFORCINGBAR", 4, 1, -1},
    Entity{"IFCREINFORCINGMESH", 9, 0, -1},
    Entity{"IFCROOF"},
    Entity{"IFCSANITARYTERMINAL"},
    Entity{"IFCSENSOR"},
    Entity{"IFCSHADINGDEVICE"},
    Entity{"IFCSLAB"},
    Entity{"IFCSOLARDEVICE"},
    Entity{"IFCSPACEHEATER"},
    Entity{"IFCSTACKTERMINAL"},
    Entity{"IFCSTAIR"},
    Entity{"IFCSTAIRFLIGHT", 4, 0, 0},
    Entity{"IFCSWITCHINGDEVICE"},
    Entity{"IFCSYSTEMFURNITUREELEMENT"},
    Entity{"IFCTANK"},
    Entity{"IFCTRANSFORMER"},
    Entity{"IFCTRANSPORTELEMENT"},
    Entity{"IFCTUBEBUNDLE"},
    Entity{"IFCUNITARYCONTROLELEMENT"},
    Entity{"IFCUNITARYEQUIPMENT"},
    Entity{"IFCVALVE"},
    Entity{"IFCVIBRATIONISOLATOR"},
    Entity{"IFCWALL"},
    Entity{"IFCWASTETERMINAL"},
    Entity{"IFCWINDOW", 2, 2, 3},
};
static_assert(std::is_sorted(kEntities.begin(), kEntities.end(), [](const Entity& a, const Entity& b) { return a.name < b.name; }));

constexpr std::size_t kTag = 7;      // Where the tag of an object is
constexpr std::size_t kTypeName = 8; // Where the kind name of a type is

const Entity* Find(std::string_view name) {
    const auto found = std::lower_bound(kEntities.begin(), kEntities.end(), name, [](const Entity& a, std::string_view b) { return a.name < b; });
    return found != kEntities.end() && found->name == name ? &*found : nullptr;
}

/// IFC2x3 has walls, columns and others of a simple kind. IFC4 only knows some of these, and they mean the same.
std::string_view WithoutCase(std::string_view entity) {
    for (const std::string_view end : {"STANDARDCASE", "ELEMENTEDCASE"}) {
        if (entity.ends_with(end)) {
            return entity.substr(0, entity.size() - end.size());
        }
    }
    return entity;
}

/// The predefined kind, when it says something
std::string KindAt(const std::vector<StepValue>& values, std::size_t at) {
    const auto isWord = [](const std::string& text) {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isalnum(c) != 0 || c == '_'; });
    };
    if (values.size() <= at || values[at].kind != StepValue::Kind::Word || !isWord(values[at].text)) {
        return {};
    }
    const auto& word = values[at].text;
    constexpr std::array<std::string_view, 3> kNothing{"NOTDEFINED", "USERDEFINED", "ELEMENT"};
    return std::find(kNothing.begin(), kNothing.end(), word) != kNothing.end() ? std::string() : word;
}

std::string Joined(std::string_view entity, const std::string& kind, IfcElementType type) {
    const bool isUsual = entity == ToIfcEntityName(type) && (kind.empty() || entity.substr(3) == kind || (type == IfcElementType::Ceiling && kind == "CEILING"));
    return isUsual || type == IfcElementType::Space ? std::string() : std::string(entity) + (kind.empty() ? "" : "." + kind);
}

std::string KindWord(std::string_view ifcClass) {
    const auto point = ifcClass.find('.');
    return point == std::string_view::npos ? std::string() : "." + std::string(ifcClass.substr(point + 1)) + ".";
}

std::string Nothing(int count) {
    std::string out;
    for (int i = 0; i < count; ++i) {
        out += ",$";
    }
    return out;
}

/// The kinds of object that the model knows. Every other object becomes a generic one.
const std::map<std::string_view, IfcElementType>& KnownTypes() {
    using enum IfcElementType;
    static const std::map<std::string_view, IfcElementType> types{
        {"IFCWALL", Wall},           {"IFCWALLSTANDARDCASE", Wall},     {"IFCWALLELEMENTEDCASE", Wall}, {"IFCCURTAINWALL", CurtainWall},
        {"IFCSLAB", Slab},           {"IFCSLABSTANDARDCASE", Slab},     {"IFCSLABELEMENTEDCASE", Slab}, {"IFCCOLUMN", Column},
        {"IFCCOLUMNSTANDARDCASE", Column}, {"IFCBEAM", Beam},           {"IFCBEAMSTANDARDCASE", Beam},  {"IFCMEMBER", Beam},
        {"IFCMEMBERSTANDARDCASE", Beam},   {"IFCFOOTING", Footing},     {"IFCPILE", Footing},           {"IFCDOOR", Door},
        {"IFCDOORSTANDARDCASE", Door},     {"IFCWINDOW", Window},       {"IFCWINDOWSTANDARDCASE", Window}, {"IFCROOF", Roof},
        {"IFCRAILING", Railing},     {"IFCRAMP", Ramp},                 {"IFCRAMPFLIGHT", Ramp},
        {"IFCSTAIR", Stair},         {"IFCSTAIRFLIGHT", Stair},         {"IFCDUCTSEGMENT", Duct},       {"IFCDUCTFITTING", Duct},
        {"IFCPIPESEGMENT", Pipe},    {"IFCPIPEFITTING", Pipe},          {"IFCSPACE", Space},            {"IFCBUILDINGELEMENTPROXY", Generic},
        {"IFCREINFORCINGBAR", Rebar},
    };
    return types;
}

} // namespace

bool IsKnownEntity(std::string_view entity) {
    return KnownTypes().contains(entity) || Find(WithoutCase(entity));
}

IfcElementType TypeFor(std::string_view entity) {
    const auto found = KnownTypes().find(entity);
    return found == KnownTypes().end() ? IfcElementType::Generic : found->second;
}

std::string ClassOf(std::string_view entity, const std::vector<StepValue>& values, IfcElementType type) {
    const auto name = WithoutCase(entity);
    const auto* known = Find(name);
    return Joined(name, known && known->before >= 0 ? KindAt(values, kTag + 1 + static_cast<std::size_t>(known->before)) : std::string(), type);
}

std::string TypeClassOf(std::string_view entity, const std::vector<StepValue>& values, IfcElementType type) {
    const auto name = WithoutCase(entity);
    const auto* known = Find(name);
    const std::size_t at = kTypeName + (name == "IFCFURNITURE" ? 2 : 1);
    return Joined(name, known && known->typeAfter >= 0 ? KindAt(values, at) : std::string(), type);
}

std::string ClassOf(const IfcElement& part) {
    return part.ifcClass.empty() || TypeFor(EntityOf(part.ifcClass)) != part.type ? ToIfcEntityName(part.type) : std::string(EntityOf(part.ifcClass));
}

std::string GroupClassOf(std::string_view entity, const std::vector<StepValue>& values) {
    // Where the predefined kind is
    static const std::map<std::string_view, std::size_t> known{
        {"IFCSYSTEM", 0}, {"IFCZONE", 0}, {"IFCGROUP", 0}, {"IFCDISTRIBUTIONSYSTEM", 6}, {"IFCDISTRIBUTIONCIRCUIT", 6}, {"IFCBUILDINGSYSTEM", 5}, {"IFCELEMENTASSEMBLY", 9}};
    const auto found = known.find(entity);
    if (found == known.end()) {
        return entity == "IFCELECTRICALCIRCUIT" ? "IFCDISTRIBUTIONCIRCUIT.ELECTRICAL" : "IFCGROUP";
    }
    const std::string kind = found->second > 0 ? KindAt(values, found->second) : std::string();
    return std::string(entity) + (kind.empty() ? "" : "." + kind);
}

std::string AfterGroupName(std::string_view ifcClass) {
    const auto entity = EntityOf(ifcClass);
    const auto kind = KindWord(ifcClass);
    if (entity == "IFCZONE") {
        return ",$,$";
    }
    if (entity == "IFCDISTRIBUTIONSYSTEM" || entity == "IFCDISTRIBUTIONCIRCUIT") {
        return ",$,$," + (kind.empty() ? "$" : kind);
    }
    if (entity == "IFCBUILDINGSYSTEM") {
        return ",$," + (kind.empty() ? "$" : kind) + ",$";
    }
    if (entity == "IFCELEMENTASSEMBLY") {
        return ",$,$,$,$,$," + (kind.empty() ? "$" : kind);
    }
    return ",$";
}

std::string_view EntityOf(std::string_view ifcClass) {
    return ifcClass.substr(0, ifcClass.find('.'));
}

std::optional<std::string> AfterTag(std::string_view ifcClass) {
    const auto* known = Find(EntityOf(ifcClass));
    if (!known) {
        return std::nullopt;
    }
    const auto kind = KindWord(ifcClass);
    return known->before < 0 ? std::string() : Nothing(known->before) + "," + (kind.empty() ? "$" : kind) + Nothing(known->after);
}

std::optional<std::string> AfterTypeName(std::string_view ifcClass) {
    const auto* known = Find(EntityOf(ifcClass));
    if (!known || known->typeAfter < 0) {
        return std::nullopt;
    }
    auto kind = KindWord(ifcClass);
    kind = "," + (kind.empty() ? ".NOTDEFINED." : kind);
    if (known->name == "IFCDOOR" || known->name == "IFCWINDOW") {
        return kind + ",.NOTDEFINED.,$,$";
    }
    return known->name == "IFCFURNITURE" ? ",.NOTDEFINED." + kind : kind; // Where it is put together comes first.
}

} // namespace spark3d::bim
