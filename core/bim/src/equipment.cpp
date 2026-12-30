#include "spark3d/bim/equipment.hpp"

#include "default_types.hpp"
#include "run_joints.hpp"

#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr const char* kEquipment = "Equipment"; // The property with the name of the kind
constexpr double kReach = 15.0;                 // Meters. A run further away is not meant.

double ValueOf(const IfcElement& device, const char* key, double EquipmentKind::* usual) {
    const auto own = device.properties.find(key);
    if (own != device.properties.end()) {
        const double value = NumberOr(own->second, 0.0);
        return value >= 0.0 && value < 1.0e9 ? value : 0.0;
    }
    const auto* kind = EquipmentKindOf(device);
    return kind ? kind->*usual : 0.0;
}

std::string_view EntityOf(std::string_view ifcClass) {
    return ifcClass.substr(0, ifcClass.find('.'));
}

/// Where a line from the device meets the run, seen from above or, for an upright run, at the height of the device
Vec3 NearestOn(const PartForm& run, const Vec3& from) {
    const Vec3& a = run.line[0];
    const Vec3& b = run.line[1];
    const Vec3 way{b.x - a.x, b.y - a.y, b.z - a.z};
    const double flat = way.x * way.x + way.y * way.y;
    const double at = flat > 1e-6 ? ((from.x - a.x) * way.x + (from.y - a.y) * way.y) / flat : (from.z - a.z) / way.z;
    const double t = std::clamp(at, 0.0, 1.0);
    return {a.x + t * way.x, a.y + t * way.y, a.z + t * way.z};
}

} // namespace

const std::vector<EquipmentKind>& EquipmentKinds() {
    using enum Service;
    static const std::vector<EquipmentKind> kKinds{
        {"Supply Diffuser", "IFCAIRTERMINAL.DIFFUSER", Air, false, {0.3, 0.3, 0.1}, 2.4, 25.0, 0.0, 0.0},
        {"Extract Grille", "IFCAIRTERMINAL.GRILLE", Air, false, {0.2, 0.2, 0.05}, 2.4, 20.0, 0.0, 0.0},
        {"Air Handling Unit", "IFCUNITARYEQUIPMENT.AIRHANDLER", Air, true, {1.2, 0.8, 1.0}, 0.0, 0.0, 0.0, 300.0},
        {"Fan", "IFCFAN", Air, true, {0.4, 0.4, 0.4}, 2.3, 0.0, 0.0, 100.0},
        {"Radiator", "IFCSPACEHEATER.RADIATOR", Heat, false, {1.0, 0.1, 0.6}, 0.12, 0.0, 1000.0, 0.0},
        {"Boiler", "IFCBOILER.WATER", Heat, true, {0.6, 0.6, 1.2}, 0.0, 0.0, 0.0, 150.0},
        {"Heat Pump", "IFCUNITARYEQUIPMENT.USERDEFINED", Heat, true, {1.1, 0.5, 1.0}, 0.1, 0.0, 0.0, 3000.0},
        {"Water Meter", "IFCFLOWMETER.WATERMETER", Water, true, {0.2, 0.1, 0.1}, 1.0, 0.0, 0.0, 0.0},
        {"Water Heater", "IFCBOILER.USERDEFINED", Water, true, {0.6, 0.6, 1.5}, 0.0, 0.0, 0.0, 2000.0},
        {"Washbasin", "IFCSANITARYTERMINAL.WASHHANDBASIN", Water, false, {0.6, 0.45, 0.2}, 0.65, 0.07, 0.0, 0.0},
        {"Kitchen Sink", "IFCSANITARYTERMINAL.SINK", Water, false, {0.8, 0.5, 0.2}, 0.7, 0.07, 0.0, 0.0},
        {"Toilet", "IFCSANITARYTERMINAL.TOILETPAN", Water, false, {0.37, 0.6, 0.42}, 0.0, 0.13, 0.0, 0.0},
        {"Shower", "IFCSANITARYTERMINAL.SHOWER", Water, false, {0.9, 0.9, 0.05}, 0.0, 0.15, 0.0, 0.0},
        {"Bathtub", "IFCSANITARYTERMINAL.BATH", Water, false, {1.7, 0.75, 0.55}, 0.0, 0.15, 0.0, 0.0},
        {"Washing Machine", "IFCELECTRICAPPLIANCE.WASHINGMACHINE", Water, false, {0.6, 0.6, 0.85}, 0.0, 0.15, 0.0, 2200.0},
        {"Socket", "IFCOUTLET.POWEROUTLET", Power, false, {0.08, 0.02, 0.08}, 0.26, 0.0, 0.0, 200.0},
        {"Switch", "IFCSWITCHINGDEVICE.TOGGLESWITCH", Power, false, {0.08, 0.02, 0.08}, 1.05, 0.0, 0.0, 0.0},
        {"Ceiling Light", "IFCLIGHTFIXTURE.POINTSOURCE", Power, false, {0.3, 0.3, 0.1}, 2.4, 0.0, 0.0, 20.0},
        {"Cooker", "IFCELECTRICAPPLIANCE.ELECTRICCOOKER", Power, false, {0.6, 0.6, 0.85}, 0.0, 0.0, 0.0, 7000.0},
        {"Distribution Board", "IFCELECTRICDISTRIBUTIONBOARD.DISTRIBUTIONBOARD", Power, true, {0.4, 0.12, 0.6}, 1.3, 0.0, 0.0, 0.0}};
    return kKinds;
}

const EquipmentKind* EquipmentKindOf(const IfcElement& part) {
    if (part.type != IfcElementType::Generic || part.ifcClass.empty()) {
        return nullptr;
    }
    const auto& kinds = EquipmentKinds();
    const auto first = [&](const auto& is) -> const EquipmentKind* {
        const auto found = std::find_if(kinds.begin(), kinds.end(), is);
        return found == kinds.end() ? nullptr : &*found;
    };
    if (const auto own = part.properties.find(kEquipment); own != part.properties.end()) {
        if (const auto* kind = first([&](const auto& each) { return own->second == each.name; })) {
            return kind;
        }
    }
    if (const auto* kind = first([&](const auto& each) { return part.ifcClass == each.ifcClass; })) {
        return kind;
    }
    return first([&](const auto& each) { return EntityOf(part.ifcClass) == EntityOf(each.ifcClass); });
}

double FlowOf(const IfcElement& device) {
    return ValueOf(device, kFlow, &EquipmentKind::flow);
}

double HeatOf(const IfcElement& device) {
    return ValueOf(device, kHeat, &EquipmentKind::heat);
}

double PowerOf(const IfcElement& device) {
    return ValueOf(device, kPower, &EquipmentKind::power);
}

Result<std::string> AddEquipment(IfcDocument& building, const EquipmentKind& kind, const std::string& level, const Vec3& base, double turnDegrees) {
    using Answer = Result<std::string>;
    if (!building.FindLevel(level)) {
        return Answer::Failure("This level is no longer in the building.");
    }
    IfcElement device{NewPartId(building, IfcElementType::Generic), "", IfcElementType::Generic, IfcDiscipline::MEP, level, "", "", "",
                      BimPhase::NewConstruction, {}, {{kEquipment, kind.name}}};
    int number = 1;
    for (const auto& each : building.Elements()) {
        number += EquipmentKindOf(each) == &kind ? 1 : 0;
    }
    device.name = std::string(kind.name) + " " + std::to_string(number);
    device.ifcClass = kind.ifcClass;
    const double x = kind.size.x * 0.5;
    const double y = kind.size.y * 0.5;
    SetForm(device, AreaForm({{{base.x - x, base.y - y, base.z}, {base.x + x, base.y - y, base.z}, {base.x + x, base.y + y, base.z}, {base.x - x, base.y + y, base.z}}}, kind.size.z));
    const std::string id = device.globalId;
    building.AddElement(std::move(device));
    if (std::abs(turnDegrees) > 1e-9) {
        if (const auto turned = TurnParts(building, {id}, base, turnDegrees); !turned) {
            return Answer::Failure(turned.error);
        }
    }
    return Answer::Success(id);
}

Result<std::vector<std::string>> ConnectToRun(IfcDocument& building, const std::string& id) {
    using Answer = Result<std::vector<std::string>>;
    const auto device = building.FindElement(id);
    const auto* kind = device ? EquipmentKindOf(*device) : nullptr;
    if (!kind || kind->service == Service::Power) {
        return Answer::Failure("Only devices for air and water can be connected to a duct or a pipe.");
    }
    const auto type = kind->service == Service::Air ? IfcElementType::Duct : IfcElementType::Pipe;
    const Vec3 middle = device->bounds.Center();
    std::optional<IfcElement> run;
    Vec3 to{};
    double least = kReach;
    for (const auto& each : building.Elements()) {
        if (each.type == type && IsServiceRun(each)) {
            const Vec3 at = NearestOn(*each.form, middle);
            const double far = std::hypot(at.x - middle.x, at.y - middle.y, at.z - middle.z);
            if (far < least) {
                least = far;
                to = at;
                run = each;
            }
        }
    }
    if (!run) {
        return Answer::Failure(type == IfcElementType::Duct ? "There is no duct near this device." : "There is no pipe near this device.");
    }
    Vec3 from = middle;
    const double up = to.z - middle.z;
    if (std::abs(up) > device->bounds.SizeZ() * 0.5) {
        from.z = up > 0.0 ? device->bounds.max.z : device->bounds.min.z;
    }
    const Vec3 corner{from.x, from.y, to.z};
    constexpr double kShort = 0.02;
    std::vector<PartForm> forms;
    const double size = type == IfcElementType::Duct ? 0.125 : 0.015;
    const bool isUpright = std::abs(corner.z - from.z) > kShort;
    const bool isBeside = std::hypot(to.x - from.x, to.y - from.y) > kShort;
    if (isUpright) {
        forms.push_back(RunForm(from, isBeside ? corner : to, size, size));
    }
    if (isBeside) {
        forms.push_back(RunForm(isUpright ? corner : from, to, size, size));
    }
    if (forms.empty()) {
        return Answer::Failure("The device is in the duct or pipe already.");
    }
    std::vector<std::string> ids;
    for (auto& form : forms) {
        form.isRound = true;
        IfcElement part{NewPartId(building, type), NewPartName(building, type), type, IfcDiscipline::MEP, device->levelGlobalId, "", run->materialName, TypeFor(building, type, run->materialName, size, size),
                        BimPhase::NewConstruction, {}, {}};
        part.systems = run->systems;
        SetForm(part, std::move(form));
        ids.push_back(part.globalId);
        building.AddElement(std::move(part));
    }
    UpdateShapes(building);
    return Answer::Success(std::move(ids));
}

} // namespace spark3d::bim
