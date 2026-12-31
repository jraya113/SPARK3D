#include "spark3d/bim/design_options.hpp"

#include "spark3d/bim/building_issues.hpp"
#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <set>

namespace spark3d::bim {

namespace {

constexpr std::string_view kOther = "SPARK3D_OPTION";
constexpr std::string_view kMain = "SPARK3D_MAIN_OPTION";
constexpr std::string_view kBetween = ": ";

DesignOption OptionFrom(const BuildingSystem& system) {
    const auto at = system.name.find(kBetween);
    const bool hasSet = at != std::string::npos;
    return {system.id, hasSet ? system.name.substr(0, at) : "", hasSet ? system.name.substr(at + kBetween.size()) : system.name, system.purpose == kMain};
}

BuildingSystem* FindOption(IfcDocument& building, std::string_view id) {
    auto& systems = building.EditSystems();
    const auto found = std::find_if(systems.begin(), systems.end(), [&](const auto& each) { return each.id == id && IsOptionPurpose(each.purpose); });
    return found == systems.end() ? nullptr : &*found;
}

/// The options that are not to be seen
std::set<std::string> HiddenOptions(const IfcDocument& building, const ChosenOptions& chosen) {
    std::set<std::string> hidden;
    const auto options = DesignOptionsOf(building);
    for (const auto& option : options) {
        const auto wish = chosen.find(option.set);
        // A set can have no main option when another program changed the file.
        const bool isKnown = wish != chosen.end() && std::any_of(options.begin(), options.end(), [&](const auto& each) { return each.id == wish->second && each.set == option.set; });
        if (isKnown ? wish->second != option.id : !option.isMain) {
            hidden.insert(option.id);
        }
    }
    return hidden;
}

bool IsIn(const IfcElement& part, const std::set<std::string>& options) {
    return std::any_of(part.systems.begin(), part.systems.end(), [&](const auto& id) { return options.contains(id); });
}

Result<bool> Gone() {
    return Result<bool>::Failure("This option is no longer in the building.");
}

} // namespace

bool IsOptionPurpose(std::string_view purpose) {
    return purpose == kOther || purpose == kMain;
}

std::vector<DesignOption> DesignOptionsOf(const IfcDocument& building) {
    std::vector<DesignOption> options;
    for (const auto& system : building.Systems()) {
        if (IsOptionPurpose(system.purpose)) {
            options.push_back(OptionFrom(system));
        }
    }
    std::stable_sort(options.begin(), options.end(), [](const auto& a, const auto& b) { return a.set < b.set; });
    return options;
}

std::string OptionOf(const IfcDocument& building, const IfcElement& part) {
    for (const auto& system : building.Systems()) {
        if (IsOptionPurpose(system.purpose) && std::find(part.systems.begin(), part.systems.end(), system.id) != part.systems.end()) {
            return system.id;
        }
    }
    return {};
}

Result<std::string> AddDesignOption(IfcDocument& building, const std::string& set, const std::string& name) {
    using Answer = Result<std::string>;
    if (set.empty() || name.empty() || set.find(kBetween) != std::string::npos) {
        return Answer::Failure("The set and the option need a name. The name of the set can't have a colon.");
    }
    bool isFirst = true;
    for (const auto& option : DesignOptionsOf(building)) {
        if (option.set == set && option.name == name) {
            return Answer::Failure("There is an option with this name already.");
        }
        isFirst = isFirst && option.set != set;
    }
    BuildingSystem system{"OPTION_" + NewIssueId(), set + std::string(kBetween) + name, "IFCGROUP", std::string(isFirst ? kMain : kOther)};
    building.EditSystems().push_back(system);
    return Answer::Success(std::move(system.id));
}

Result<bool> MakeMainOption(IfcDocument& building, std::string_view id) {
    auto* option = FindOption(building, id);
    if (!option) {
        return Gone();
    }
    const std::string set = OptionFrom(*option).set;
    for (auto& each : building.EditSystems()) {
        if (IsOptionPurpose(each.purpose) && OptionFrom(each).set == set) {
            each.purpose = each.id == id ? kMain : kOther;
        }
    }
    return Result<bool>::Success(true);
}

Result<bool> RemoveDesignOption(IfcDocument& building, std::string_view id) {
    auto* option = FindOption(building, id);
    if (!option) {
        return Gone();
    }
    const DesignOption old = OptionFrom(*option);
    std::vector<std::string> parts;
    for (const auto& part : building.Elements()) {
        if (std::find(part.systems.begin(), part.systems.end(), id) != part.systems.end()) {
            parts.push_back(part.globalId);
        }
    }
    for (const auto& part : parts) {
        building.RemoveElement(part);
    }
    std::erase_if(building.EditSystems(), [&](const auto& each) { return each.id == old.id; });
    const auto left = DesignOptionsOf(building);
    const auto next = std::find_if(left.begin(), left.end(), [&](const auto& each) { return each.set == old.set; });
    return old.isMain && next != left.end() ? MakeMainOption(building, next->id) : Result<bool>::Success(true);
}

Result<bool> PutIntoOption(IfcDocument& building, const std::vector<std::string>& parts, std::string_view id) {
    if (!id.empty() && !FindOption(building, id)) {
        return Gone();
    }
    std::set<std::string> options;
    for (const auto& each : DesignOptionsOf(building)) {
        options.insert(each.id);
    }
    const std::set<std::string_view> all(parts.begin(), parts.end());
    for (auto& part : building.EditElements()) {
        const bool isFilling = part.type == IfcElementType::Door || part.type == IfcElementType::Window;
        if (!all.contains(part.globalId) && !(isFilling && all.contains(part.hostGlobalId))) {
            continue;
        }
        std::erase_if(part.systems, [&](const auto& each) { return options.contains(each); });
        if (!id.empty()) {
            part.systems.emplace_back(id);
        }
    }
    return Result<bool>::Success(true);
}

IfcDocument WithOptions(const IfcDocument& building, const ChosenOptions& chosen) {
    IfcDocument out = building;
    const auto hidden = HiddenOptions(building, chosen);
    if (hidden.empty()) {
        return out;
    }
    std::erase_if(out.EditElements(), [&](const auto& part) { return IsIn(part, hidden); });
    std::erase_if(out.EditSystems(), [&](const auto& each) { return hidden.contains(each.id); });
    if (!chosen.empty()) {
        UpdateShapes(out); // Walls meet others now.
    }
    return out;
}

bool HasOtherOptions(const IfcDocument& building) {
    const auto hidden = HiddenOptions(building, {});
    return !hidden.empty() && std::any_of(building.Elements().begin(), building.Elements().end(), [&](const auto& part) { return IsIn(part, hidden); });
}

} // namespace spark3d::bim
