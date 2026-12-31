// What the steps of ChangeBuilding take from their JSON. The functions throw std::invalid_argument when a value does not fit.
#pragma once

#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>
#include <string>
#include <vector>

namespace spark3d::bim::requests {

using json = nlohmann::json;
using Made = Result<std::string>;

inline constexpr double kMm = 1000.0; // In a meter

inline double Meters(const json& step, const char* key, double otherwise) {
    return step.value(key, otherwise) / kMm;
}

/// Throws std::invalid_argument when it is no point.
inline Vec3 PointFrom(const json& at, const char* key) {
    if (!at.is_array() || at.size() < 2 || at.size() > 3) {
        throw std::invalid_argument(std::string("\"") + key + "\" has to be [x, y] or [x, y, z] in mm");
    }
    return {at[0].get<double>() / kMm, at[1].get<double>() / kMm, at.size() == 3 ? at[2].get<double>() / kMm : 0.0};
}

/// Throws std::invalid_argument when there is no such point.
inline Vec3 PointOf(const json& step, const char* key) {
    return PointFrom(step.contains(key) ? step[key] : json(), key);
}

inline std::vector<Vec3> PointsOf(const json& list, const char* key) {
    if (!list.is_array()) {
        throw std::invalid_argument(std::string("\"") + key + "\" has to be a list of points");
    }
    std::vector<Vec3> out;
    for (const auto& at : list) {
        out.push_back(PointFrom(at, key));
    }
    return out;
}

/// The outer edge and the holes
inline std::vector<std::vector<Vec3>> OutlineOf(const json& step) {
    std::vector<std::vector<Vec3>> out{PointsOf(step["outline"], "outline")};
    for (const auto& hole : step.value("holes", json::array())) {
        out.push_back(PointsOf(hole, "holes"));
    }
    return out;
}

/// Finds one by its ID or its name. Throws when there is none, or several.
template <typename List, typename NameOf>
std::string IdIn(const List& list, const std::string& asked, const char* what, const NameOf& isIt) {
    std::string found;
    int count = 0;
    for (const auto& each : list) {
        if (each.globalId == asked) {
            return asked;
        }
        if (each.name == asked && isIt(each)) {
            found = each.globalId;
            ++count;
        }
    }
    if (count != 1) {
        throw std::invalid_argument((count == 0 ? "There is no " : "Several have this name, give the ID: ") + std::string(what) + " \"" + asked + "\"");
    }
    return found;
}

inline std::string LevelOf(const IfcDocument& building, const json& step, const char* key = "level") {
    if (building.Levels().empty()) {
        throw std::invalid_argument("The building has no level yet");
    }
    if (!step.contains(key)) {
        return building.Levels().front().globalId;
    }
    return IdIn(building.Levels(), step[key].get<std::string>(), "level", [](const auto&) { return true; });
}

inline std::string PartOf(const IfcDocument& building, const json& step, const char* key = "part") {
    if (!step.contains(key)) {
        throw std::invalid_argument(std::string("\"") + key + "\" is missing");
    }
    return IdIn(building.Elements(), step[key].get<std::string>(), key, [](const auto&) { return true; });
}

/// The level that comes above another one
inline std::string LevelAbove(const IfcDocument& building, const json& step, const std::string& base) {
    if (step.contains("top_level")) {
        return LevelOf(building, step, "top_level");
    }
    const double height = building.FindLevel(base)->elevationMeters;
    const IfcLevel* next = nullptr;
    for (const auto& level : building.Levels()) {
        if (level.elevationMeters > height && (!next || level.elevationMeters < next->elevationMeters)) {
            next = &level;
        }
    }
    if (!next) {
        throw std::invalid_argument("There is no level above. Add one first");
    }
    return next->globalId;
}

/// What a step makes: its ID, its name and its material when the step gives none
struct New {
    std::string id;
    std::string name;
    std::string material;
};

inline New NewOf(const IfcDocument& building, const json& step, IfcElementType type, const char* material) {
    return {NewPartId(building, type), step.value("name", NewPartName(building, type)), step.value("material", std::string(material))};
}

} // namespace spark3d::bim::requests
