#include "spark3d/bim/schedules.hpp"

#include "service_lists.hpp"
#include "structure_lists.hpp"

#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/part_marks.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <map>
#include <sstream>
#include <tuple>
#include <utility>

namespace spark3d::bim {

namespace {

using Field = ScheduleColumn::Field;

ScheduleCell Text(std::string text) {
    return {std::move(text), std::nullopt};
}

ScheduleCell Value(double number) {
    return {{}, number};
}

std::string LevelName(const IfcDocument& building, const IfcElement& part) {
    const auto level = building.FindLevel(part.levelGlobalId);
    return level ? level->name : std::string();
}

Schedule PartList(const IfcDocument& building) {
    Schedule list{{{"Part", ""}, {"Level", ""}, {"Material", "", Field::Material}, {"Number", ""}, {"Volume", "m3"}, {"Weight", "kg"}}, {}};
    struct Sum {
        std::vector<std::string> ids;
        double volume = 0.0;
        double mass = 0.0;
    };
    std::map<std::tuple<IfcElementType, std::string, std::string>, Sum> sums;
    const PartAmounts amounts(building);
    std::map<std::string, std::string> levels;
    for (const auto& level : building.Levels()) {
        levels[level.globalId] = level.name;
    }
    for (const auto& part : building.Elements()) {
        auto& sum = sums[{part.type, levels[part.levelGlobalId], part.materialName}];
        sum.ids.push_back(part.globalId);
        sum.volume += amounts.VolumeOf(part);
        sum.mass += amounts.MassOf(part);
    }
    for (auto& [key, sum] : sums) {
        const auto& [type, level, material] = key;
        const auto count = static_cast<double>(sum.ids.size());
        list.lines.push_back({std::move(sum.ids), {Text(KindName(type)), Text(level), Text(material), Value(count), Value(sum.volume), Value(sum.mass)}});
    }
    return list;
}

std::optional<OpeningPlace> PlaceOf(const IfcDocument& building, const IfcElement& opening) {
    const auto wall = building.FindElement(opening.hostGlobalId);
    return wall ? PlaceIn(*wall, opening) : std::nullopt;
}

Schedule OpeningList(const IfcDocument& building) {
    Schedule list{{{"Mark", "", Field::Mark},
                   {"Kind", ""},
                   {"Name", "", Field::Name},
                   {"Level", ""},
                   {"Width", "m", Field::Width},
                   {"Height", "m", Field::Height},
                   {"Above floor", "m", Field::Sill},
                   {"Material", "", Field::Material}},
                  {}};
    const auto marks = MarksOf(building);
    for (const auto& part : building.Elements()) {
        if (part.type != IfcElementType::Door && part.type != IfcElementType::Window) {
            continue;
        }
        const auto mark = marks.find(part.globalId);
        const auto place = PlaceOf(building, part);
        list.lines.push_back({{part.globalId},
                              {Text(mark == marks.end() ? std::string() : mark->second), Text(KindName(part.type)), Text(part.name), Text(LevelName(building, part)),
                               Value(place ? place->width : PlanSizeOf(part).length), Value(place ? place->height : part.bounds.SizeZ()),
                               place ? Value(place->sill) : Text({}), Text(part.materialName)}});
    }
    std::stable_sort(list.lines.begin(), list.lines.end(), [](const ScheduleLine& a, const ScheduleLine& b) { return a.cells[0].text < b.cells[0].text; });
    return list;
}

Schedule RoomList(const IfcDocument& building) {
    Schedule list{{{"Name", "", Field::Name}, {"Level", ""}, {"Area", "m2"}, {"Height", "m"}, {"Volume", "m3"}}, {}};
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Space) {
            list.lines.push_back({{part.globalId},
                                  {Text(part.name), Text(LevelName(building, part)), Value(FootprintArea(part)), Value(part.bounds.SizeZ()), Value(SolidVolume(part))}});
        }
    }
    return list;
}

/// Each layer counts for its own material.
Schedule MaterialList(const IfcDocument& building) {
    Schedule list{{{"Material", ""}, {"Volume", "m3"}, {"Weight", "kg"}, {"Carbon footprint", "kg CO2e"}}, {}};
    for (const auto& row : BimConstraints::ComputeMaterialCarbonTakeoff(building)) {
        list.lines.push_back({{}, {Text(row.materialName), Value(row.volumeM3), Value(row.estimatedMassKg), Value(row.embodiedCarbonKgCO2e)}});
    }
    return list;
}

Schedule TypeList(const IfcDocument& building) {
    Schedule list{{{"Kind", ""}, {"Type", "", Field::Name}, {"Number", ""}, {"Volume", "m3"}, {"Cost of 1 m3", "", Field::Cost}, {"Cost", ""}}, {}};
    const PartAmounts amounts(building);
    std::map<std::string, std::pair<int, double>> found;
    for (const auto& part : building.Elements()) {
        auto& [count, volume] = found[part.familyTypeId];
        ++count;
        volume += amounts.VolumeOf(part);
    }
    for (const auto& type : building.FamilyTypes()) {
        const auto [count, volume] = found[type.typeId];
        const bool hasCost = type.unitCostPerM3 > 0.0;
        list.lines.push_back({{type.typeId},
                              {Text(KindName(type.category)), Text(type.typeName), Value(count), Value(volume), hasCost ? Value(type.unitCostPerM3) : Text({}),
                               hasCost ? Value(volume * type.unitCostPerM3) : Text({})}});
    }
    return list;
}

/// A number with a point or a comma, whatever language the computer has
std::optional<double> NumberOf(std::string text) {
    std::replace(text.begin(), text.end(), ',', '.');
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double number = 0.0;
    if (!(in >> number) || !(in >> std::ws).eof() || !std::isfinite(number)) {
        return std::nullopt;
    }
    return number;
}

Result<bool> ChangeType(IfcDocument& building, const std::string& id, Field field, const std::string& value) {
    using Out = Result<bool>;
    auto type = building.FindFamilyType(id);
    if (!type) {
        return Out::Failure("This type is no longer there");
    }
    if (field == Field::Name) {
        type->typeName = value;
    } else {
        const auto cost = value.empty() ? std::optional(0.0) : NumberOf(value);
        if (field != Field::Cost || !cost || *cost < 0.0) {
            return Out::Failure("The cost has to be a number");
        }
        type->unitCostPerM3 = *cost;
    }
    return StoreType(building, *type);
}

Result<bool> ChangeOpeningSize(IfcDocument& building, IfcElement& part, Field field, const std::string& value) {
    using Out = Result<bool>;
    const auto size = NumberOf(value);
    const auto wall = building.FindElement(part.hostGlobalId);
    auto place = PlaceOf(building, part);
    if (!size || *size < 0.0) {
        return Out::Failure("The size has to be a number in meters");
    }
    if (!wall || !place) {
        return Out::Failure(part.name + " is not in a wall, so its size cannot be changed here");
    }
    if (field == Field::Width) {
        place->offset += (place->width - *size) * 0.5; // The middle stays.
        place->width = *size;
    } else {
        (field == Field::Height ? place->height : place->sill) = *size;
    }
    if (const auto put = PutInto(*wall, part, *place); !put) {
        return put;
    }
    building.UpdateElement(part);
    return Out::Success(true);
}

Result<bool> ChangePart(IfcDocument& building, const std::string& id, Field field, const std::string& value) {
    using Out = Result<bool>;
    auto part = building.FindElement(id);
    if (!part) {
        return Out::Failure("This part is no longer there");
    }
    switch (field) {
    case Field::Name:
        part->name = value;
        break;
    case Field::Material:
        part->materialName = value;
        break;
    case Field::Mark:
        for (const auto& [other, mark] : MarksOf(building)) {
            if (other != id && mark == value) {
                return Out::Failure("Another door or window has the mark " + value);
            }
        }
        if (value.empty()) {
            part->properties.erase(kMark);
        } else {
            part->properties[kMark] = value;
        }
        break;
    case Field::Width:
    case Field::Height:
    case Field::Sill:
        return ChangeOpeningSize(building, *part, field, value);
    default:
        return Out::Failure("This value follows from the building");
    }
    building.UpdateElement(*part);
    return Out::Success(true);
}

} // namespace

Schedule ScheduleOf(const IfcDocument& building, ScheduleKind kind) {
    if (HasSiteParts(building)) {
        return ScheduleOf(WithoutSite(building), kind);
    }
    switch (kind) {
    case ScheduleKind::Openings:
        return OpeningList(building);
    case ScheduleKind::Rooms:
        return RoomList(building);
    case ScheduleKind::Materials:
        return MaterialList(building);
    case ScheduleKind::Types:
        return TypeList(building);
    case ScheduleKind::Steel:
        return StructureList(building, false);
    case ScheduleKind::Bars:
        return StructureList(building, true);
    case ScheduleKind::Runs:
        return RunList(building);
    case ScheduleKind::Equipment:
        return DeviceList(building);
    case ScheduleKind::Circuits:
        return CircuitList(building);
    default:
        return PartList(building);
    }
}

Result<bool> ChangeSchedule(IfcDocument& building, ScheduleKind kind, const std::vector<std::string>& ids, ScheduleColumn::Field field, const std::string& value) {
    using Out = Result<bool>;
    if (ids.empty() || field == Field::None) {
        return Out::Failure("This value follows from the building");
    }
    if (value.empty() && field == Field::Name) {
        return Out::Failure("The name cannot be empty");
    }
    IfcDocument changed = building;
    for (const auto& id : ids) {
        const auto done = kind == ScheduleKind::Types ? ChangeType(changed, id, field, value) : ChangePart(changed, id, field, value);
        if (!done) {
            return done;
        }
    }
    if (kind != ScheduleKind::Types && field != Field::Name && field != Field::Mark) {
        FitTypes(changed, ids);
    }
    UpdateShapes(changed);
    building = std::move(changed);
    return Out::Success(true);
}

} // namespace spark3d::bim
