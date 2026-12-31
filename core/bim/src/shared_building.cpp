#include "spark3d/bim/shared_building.hpp"

#include "spark3d/bim/building_issues.hpp"
#include "spark3d/bim/part_details.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr std::string_view kPlace = "SPARK3D_SHARED";
constexpr std::string_view kArea = "SPARK3D_WORK_AREA";
constexpr std::string_view kTaken = "SPARK3D_TAKEN";
constexpr std::string_view kTakenId = "TAKEN_"; // And the ID of the level or the work area
constexpr std::string_view kPlaceId = "SHARED_PLACE";

template <class Number>
bool ReadNumber(std::string_view text, Number& number) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc() && end == text.data() + text.size() && number > 0;
}

std::map<std::string, std::string> TakenOf(const IfcDocument& building) {
    std::map<std::string, std::string> taken;
    for (const auto& system : building.Systems()) {
        if (system.purpose == kTaken && system.id.starts_with(kTakenId)) {
            taken[system.id.substr(kTakenId.size())] = system.name;
        }
    }
    return taken;
}

std::set<std::string> OwnAreasOf(const IfcDocument& building) {
    std::set<std::string> areas;
    for (const auto& system : building.Systems()) {
        if (system.purpose == kArea) {
            areas.insert(system.id);
        }
    }
    return areas;
}

std::map<std::string_view, const IfcElement*> PartsOf(const IfcDocument& building) {
    std::map<std::string_view, const IfcElement*> parts;
    for (const auto& part : building.Elements()) {
        if (!IsDetail(part)) {
            parts.emplace(part.globalId, &part);
        }
    }
    return parts;
}

Result<bool> Gone() {
    return Result<bool>::Failure("This work area is no longer in the building.");
}

} // namespace

bool IsTeamPurpose(std::string_view purpose) {
    return purpose == kPlace || purpose == kArea || purpose == kTaken;
}

std::optional<SharedPlace> SharedPlaceOf(const IfcDocument& building) {
    for (const auto& system : building.Systems()) {
        if (system.purpose != kPlace) {
            continue;
        }
        // The vault, the file, the version, and the rest is the name of the person.
        std::string_view rest = system.name;
        std::string_view pieces[3];
        for (auto& piece : pieces) {
            const auto end = rest.find(' ');
            if (end == std::string_view::npos) {
                return std::nullopt;
            }
            piece = rest.substr(0, end);
            rest.remove_prefix(end + 1);
        }
        SharedPlace place{std::string(pieces[0]), 0, 0, std::string(rest)};
        return !place.vault.empty() && ReadNumber(pieces[1], place.file) && ReadNumber(pieces[2], place.version) ? std::optional(place) : std::nullopt;
    }
    return std::nullopt;
}

void SetSharedPlace(IfcDocument& building, const std::optional<SharedPlace>& place) {
    auto& systems = building.EditSystems();
    std::erase_if(systems, [](const auto& each) { return each.purpose == kPlace; });
    if (place) {
        systems.push_back({std::string(kPlaceId), place->vault + ' ' + std::to_string(place->file) + ' ' + std::to_string(place->version) + ' ' + place->person,
                           "IFCGROUP", std::string(kPlace)});
    }
}

IfcDocument WithoutTeam(IfcDocument building, bool forFile) {
    std::erase_if(building.EditSystems(), [&](const auto& each) { return each.purpose == kPlace || (forFile && each.purpose == kTaken); });
    return building;
}

std::vector<WorkArea> WorkAreasOf(const IfcDocument& building) {
    std::map<std::string_view, int> counts;
    for (const auto& part : building.Elements()) {
        if (IsDetail(part)) {
            continue;
        }
        ++counts[part.levelGlobalId];
        for (const auto& system : part.systems) {
            ++counts[system];
        }
    }
    auto levels = building.Levels();
    std::stable_sort(levels.begin(), levels.end(), [](const auto& a, const auto& b) { return a.elevationMeters < b.elevationMeters; });
    const auto taken = TakenOf(building);
    std::vector<WorkArea> areas;
    const auto add = [&](const std::string& id, const std::string& name, bool isLevel) {
        const auto by = taken.find(id);
        const auto count = counts.find(id);
        areas.push_back({id, name, isLevel, count == counts.end() ? 0 : count->second, by == taken.end() ? std::string() : by->second});
    };
    for (const auto& level : levels) {
        add(level.globalId, level.name, true);
    }
    for (const auto& system : building.Systems()) {
        if (system.purpose == kArea) {
            add(system.id, system.name, false);
        }
    }
    return areas;
}

Result<std::string> AddWorkArea(IfcDocument& building, const std::string& name) {
    using Answer = Result<std::string>;
    if (name.empty()) {
        return Answer::Failure("The work area needs a name.");
    }
    const auto areas = WorkAreasOf(building);
    if (std::any_of(areas.begin(), areas.end(), [&](const auto& each) { return each.name == name; })) {
        return Answer::Failure("There is a level or a work area with this name already.");
    }
    BuildingSystem system{"AREA_" + NewIssueId(), name, "IFCGROUP", std::string(kArea)};
    building.EditSystems().push_back(system);
    return Answer::Success(std::move(system.id));
}

Result<bool> RemoveWorkArea(IfcDocument& building, std::string_view id) {
    if (!OwnAreasOf(building).contains(std::string(id))) {
        return Gone();
    }
    const std::string area(id); // Can be a piece of what is erased now.
    if (const auto taken = TakenOf(building); taken.contains(area)) {
        return Result<bool>::Failure(taken.at(area) + " has taken this work area. It has to be given back first.");
    }
    std::erase_if(building.EditSystems(), [&](const auto& each) { return each.id == area; });
    for (auto& part : building.EditElements()) {
        std::erase(part.systems, area);
    }
    return Result<bool>::Success(true);
}

Result<bool> PutIntoWorkArea(IfcDocument& building, const std::vector<std::string>& parts, std::string_view id) {
    const auto areas = OwnAreasOf(building);
    const std::string area(id);
    if (!area.empty() && !areas.contains(area)) {
        return Gone();
    }
    const std::set<std::string_view> all(parts.begin(), parts.end());
    for (auto& part : building.EditElements()) {
        const bool isFilling = part.type == IfcElementType::Door || part.type == IfcElementType::Window;
        if (all.contains(part.globalId) || (isFilling && all.contains(part.hostGlobalId))) {
            std::erase_if(part.systems, [&](const auto& each) { return areas.contains(each); });
            if (!area.empty()) {
                part.systems.push_back(area);
            }
        }
    }
    return Result<bool>::Success(true);
}

Result<bool> TakeWorkArea(IfcDocument& building, const std::string& id, const std::string& person) {
    const auto areas = WorkAreasOf(building);
    const auto area = std::find_if(areas.begin(), areas.end(), [&](const auto& each) { return each.id == id; });
    if (area == areas.end()) {
        return Gone();
    }
    if (!person.empty() && !area->takenBy.empty() && area->takenBy != person) {
        return Result<bool>::Failure(area->takenBy + " has taken " + area->name + ".");
    }
    auto& systems = building.EditSystems();
    const std::string key = std::string(kTakenId) + id;
    std::erase_if(systems, [&](const auto& each) { return each.id == key; });
    if (!person.empty()) {
        systems.push_back({key, person, "IFCGROUP", std::string(kTaken)});
    }
    return Result<bool>::Success(true);
}

std::string ProblemOfChange(const IfcDocument& before, const IfcDocument& after, const std::string& person) {
    const auto areas = WorkAreasOf(before);
    std::map<std::string_view, const WorkArea*> closed;
    for (const auto& area : areas) {
        if (!area.takenBy.empty() && area.takenBy != person) {
            closed.emplace(area.id, &area);
        }
    }
    if (closed.empty()) {
        return {};
    }
    const auto reasonFor = [&](const IfcElement& part) -> std::string {
        auto area = closed.find(part.levelGlobalId);
        for (auto system = part.systems.begin(); area == closed.end() && system != part.systems.end(); ++system) {
            area = closed.find(*system);
        }
        return area == closed.end() ? std::string() : area->second->takenBy + " has taken " + area->second->name + ", so " + part.name + " can't be changed.";
    };
    const auto old = PartsOf(before);
    const auto now = PartsOf(after);
    for (const auto& [id, part] : old) {
        const auto same = now.find(id);
        if (same != now.end() && IsSamePart(*part, *same->second)) {
            continue;
        }
        std::string reason = reasonFor(*part);
        if (reason.empty() && same != now.end()) {
            reason = reasonFor(*same->second);
        }
        if (!reason.empty()) {
            return reason;
        }
    }
    for (const auto& [id, part] : now) {
        if (std::string reason = old.contains(id) ? std::string() : reasonFor(*part); !reason.empty()) {
            return reason;
        }
    }
    for (const auto& level : before.Levels()) {
        if (const auto area = closed.find(level.globalId); area != closed.end() && after.FindLevel(level.globalId) != level) {
            return area->second->takenBy + " has taken " + level.name + ", so it can't be changed.";
        }
    }
    return {};
}

} // namespace spark3d::bim
