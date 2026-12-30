#include "service_lists.hpp"

#include "run_joints.hpp"

#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/circuits.hpp"
#include "spark3d/bim/equipment.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_details.hpp"

#include <cmath>
#include <map>
#include <tuple>
#include <utility>

namespace spark3d::bim {

namespace {

ScheduleCell Text(std::string text) {
    return {std::move(text), std::nullopt};
}
ScheduleCell Value(double number) {
    return {{}, number};
}
ScheduleCell ValueOrNothing(double number) {
    return number > 0.0 ? Value(number) : Text({});
}

std::string SizeName(const IfcElement& part) {
    if (IsDetail(part)) {
        return part.name;
    }
    const auto mm = [](double meters) { return std::to_string(std::lround(meters * 1000.0)); };
    return IsRound(part.type, *part.form) ? "Ø " + mm(part.form->width) : mm(part.form->width) + " x " + mm(part.form->height);
}

} // namespace

Schedule RunList(const IfcDocument& building) {
    Schedule list{{{"Kind", ""}, {"Size", ""}, {"Material", "", ScheduleColumn::Field::Material}, {"Number", ""}, {"Length", "m"}, {"Weight", "kg"}}, {}};
    struct Sum {
        std::vector<std::string> ids;
        double length = 0.0;
        double mass = 0.0;
    };
    std::map<std::tuple<IfcElementType, bool, std::string, std::string>, Sum> sums;
    const PartAmounts amounts(building);
    for (const auto& part : building.Elements()) {
        const bool isFitting = IsDetail(part) && (part.type == IfcElementType::Duct || part.type == IfcElementType::Pipe);
        if (!isFitting && !IsServiceRun(part)) {
            continue;
        }
        auto& sum = sums[{part.type, isFitting, SizeName(part), part.materialName}];
        sum.ids.push_back(part.globalId);
        sum.mass += amounts.MassOf(part);
        sum.length += isFitting ? 0.0 : AxesOf(*part.form).length;
    }
    for (auto& [key, sum] : sums) {
        const auto& [type, isFitting, size, material] = key;
        const auto count = static_cast<double>(sum.ids.size());
        list.lines.push_back({std::move(sum.ids), {Text(KindName(type)), Text(size), Text(material), Value(count), ValueOrNothing(sum.length), Value(sum.mass)}});
    }
    return list;
}

Schedule DeviceList(const IfcDocument& building) {
    Schedule list{{{"Name", "", ScheduleColumn::Field::Name}, {"Kind", ""}, {"Level", ""}, {"Flow", "l/s"}, {"Heat", "W"}, {"Power", "W"}}, {}};
    for (const auto& part : building.Elements()) {
        if (const auto* kind = EquipmentKindOf(part)) {
            const auto level = building.FindLevel(part.levelGlobalId);
            list.lines.push_back({{part.globalId}, {Text(part.name), Text(kind->name), Text(level ? level->name : std::string()), ValueOrNothing(FlowOf(part)), ValueOrNothing(HeatOf(part)), ValueOrNothing(PowerOf(part))}});
        }
    }
    return list;
}

Schedule CircuitList(const IfcDocument& building) {
    Schedule list{{{"Circuit", ""}, {"Board", ""}, {"Devices", ""}, {"Load", "W"}, {"Current", "A"}, {"Breaker", "A"}, {"Voltage", "V"}, {"Cable", ""}, {"Length", "m"}, {"Voltage drop", "%"}}, {}};
    for (auto& each : CircuitsOf(building)) {
        const auto count = static_cast<double>(each.devices.size());
        list.lines.push_back({std::move(each.devices),
                              {Text(each.name), Text(each.board), Value(count), Value(each.load), Value(each.current), Value(each.breaker), Value(each.voltage), Text(each.cable), Value(each.length), Value(each.drop)}});
    }
    return list;
}

} // namespace spark3d::bim
