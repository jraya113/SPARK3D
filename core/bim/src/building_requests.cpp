#include "spark3d/bim/building_requests.hpp"

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/mcp_server.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>

namespace spark3d::bim {

namespace {

using json = nlohmann::json;
using Made = Result<std::string>;

constexpr double kMm = 1000.0; // In a meter

double Meters(const json& step, const char* key, double otherwise) {
    return step.value(key, otherwise) / kMm;
}

/// Throws std::invalid_argument when it is no point.
Vec3 PointFrom(const json& at, const char* key) {
    if (!at.is_array() || at.size() < 2 || at.size() > 3) {
        throw std::invalid_argument(std::string("\"") + key + "\" has to be [x, y] or [x, y, z] in mm");
    }
    return {at[0].get<double>() / kMm, at[1].get<double>() / kMm, at.size() == 3 ? at[2].get<double>() / kMm : 0.0};
}

/// Throws std::invalid_argument when there is no such point.
Vec3 PointOf(const json& step, const char* key) {
    return PointFrom(step.contains(key) ? step[key] : json(), key);
}

std::vector<Vec3> PointsOf(const json& list, const char* key) {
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
std::vector<std::vector<Vec3>> OutlineOf(const json& step) {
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

std::string LevelOf(const IfcDocument& building, const json& step, const char* key = "level") {
    if (building.Levels().empty()) {
        throw std::invalid_argument("The building has no level yet");
    }
    if (!step.contains(key)) {
        return building.Levels().front().globalId;
    }
    return IdIn(building.Levels(), step[key].get<std::string>(), "level", [](const auto&) { return true; });
}

std::string PartOf(const IfcDocument& building, const json& step, const char* key = "part") {
    if (!step.contains(key)) {
        throw std::invalid_argument(std::string("\"") + key + "\" is missing");
    }
    return IdIn(building.Elements(), step[key].get<std::string>(), key, [](const auto&) { return true; });
}

/// The level that comes above another one
std::string LevelAbove(const IfcDocument& building, const json& step, const std::string& base) {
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

New NewOf(const IfcDocument& building, const json& step, IfcElementType type, const char* material) {
    return {NewPartId(building, type), step.value("name", NewPartName(building, type)), step.value("material", std::string(material))};
}

using Step = Made (*)(IfcDocument& building, const json& step);

Made AddLevel(IfcDocument& building, const json& step) {
    IfcLevel level;
    level.globalId = NewLevelId(building);
    level.name = step.value("name", "Level " + std::to_string(building.Levels().size() + 1));
    double highest = -3.0;
    for (const auto& each : building.Levels()) {
        highest = std::max(highest, each.elevationMeters);
    }
    level.elevationMeters = Meters(step, "elevation", (highest + 3.0) * kMm);
    building.AddLevel(level);
    return Made::Success(level.globalId);
}

Made AddWall(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Wall, "Concrete C30");
    return BimAuthoring::AddWallBetween(building, made.id, made.name, LevelOf(building, step), PointOf(step, "from"), PointOf(step, "to"), Meters(step, "thickness", 200),
                                        Meters(step, "height", 3000), made.material);
}

Made AddOpening(IfcDocument& building, const json& step) {
    const bool isDoor = step["do"] == "door";
    const auto type = isDoor ? IfcElementType::Door : IfcElementType::Window;
    const auto made = NewOf(building, step, type, isDoor ? "Wood" : "Glass");
    return BimAuthoring::AddHostedOpening(building, PartOf(building, step, "wall"), made.id, made.name, type, Meters(step, "offset", 1000), Meters(step, "sill", isDoor ? 0 : 900),
                                          Meters(step, "width", isDoor ? 900 : 1200), Meters(step, "height", isDoor ? 2100 : 1200), made.material);
}

Made AddArea(IfcDocument& building, const json& step) {
    const auto level = LevelOf(building, step);
    if (step.contains("outline")) {
        const auto type = step["do"] == "room" ? IfcElementType::Space : step["do"] == "roof" ? IfcElementType::Roof : IfcElementType::Slab;
        const auto made = NewOf(building, step, type, "Concrete C30");
        const double height = type == IfcElementType::Space ? Meters(step, "height", 2700) : Meters(step, "thickness", type == IfcElementType::Roof ? 300 : 250);
        return BimAuthoring::AddOutline(building, made.id, made.name, level, type, OutlineOf(step), height, made.material);
    }
    const Vec3 a = PointOf(step, "from");
    const Vec3 b = PointOf(step, "to");
    const double minX = std::min(a.x, b.x);
    const double minY = std::min(a.y, b.y);
    const double maxX = std::max(a.x, b.x);
    const double maxY = std::max(a.y, b.y);
    if (step["do"] == "room") {
        const auto made = NewOf(building, step, IfcElementType::Space, "");
        return BimAuthoring::AddRoomSpace(building, made.id, made.name, level, minX, minY, maxX, maxY, Meters(step, "height", 2700));
    }
    if (step["do"] == "roof") {
        const auto made = NewOf(building, step, IfcElementType::Roof, "Concrete C30");
        return BimAuthoring::AddRoof(building, made.id, made.name, level, minX, minY, maxX, maxY, Meters(step, "thickness", 300), made.material);
    }
    const auto made = NewOf(building, step, IfcElementType::Slab, "Concrete C30");
    return BimAuthoring::AddSlab(building, made.id, made.name, level, minX, minY, maxX, maxY, Meters(step, "thickness", 250), made.material);
}

Made AddColumn(IfcDocument& building, const json& step) {
    const auto level = LevelOf(building, step);
    const Vec3 at = PointOf(step, "at");
    if (step["do"] == "footing") {
        const auto made = NewOf(building, step, IfcElementType::Footing, "Concrete C30");
        const double size = Meters(step, "size", 1300);
        return BimAuthoring::AddFooting(building, made.id, made.name, level, at.x, at.y, size, size, Meters(step, "thickness", 500), made.material);
    }
    const auto made = NewOf(building, step, IfcElementType::Column, "Steel S355");
    return BimAuthoring::AddStructuralColumn(building, made.id, made.name, level, LevelAbove(building, step, level), at.x, at.y, Meters(step, "size", 300), made.material);
}

Made AddBeam(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Beam, "Steel S355");
    return BimAuthoring::AddStructuralBeam(building, made.id, made.name, LevelOf(building, step), PointOf(step, "from"), PointOf(step, "to"), Meters(step, "width", 250),
                                           Meters(step, "height", 400), Meters(step, "below", 0), made.material);
}

Made AddStair(IfcDocument& building, const json& step) {
    const auto level = LevelOf(building, step);
    const Vec3 at = PointOf(step, "at");
    const auto made = NewOf(building, step, IfcElementType::Stair, "Concrete C30");
    return BimAuthoring::AddStair(building, made.id, made.name, level, LevelAbove(building, step, level), at.x, at.y, Meters(step, "width", 1200), Meters(step, "length", 4760),
                                  step.value("steps", 17), made.material);
}

Made AddRun(IfcDocument& building, const json& step) {
    const bool isDuct = step["do"] == "duct";
    const auto type = isDuct ? IfcElementType::Duct : IfcElementType::Pipe;
    const auto made = NewOf(building, step, type, isDuct ? "Galvanized Steel" : "Copper");
    const auto level = LevelOf(building, step);
    const double base = building.FindLevel(level)->elevationMeters;
    Vec3 from = PointOf(step, "from");
    Vec3 to = PointOf(step, "to");
    from.z += base; // The heights of the points count from the level.
    to.z += base;
    const double width = Meters(step, "width", isDuct ? 400 : 60);
    const auto run = BimAuthoring::AddMepRun(building, made.id, level, type, {from, to}, width, Meters(step, "height", isDuct ? 250 : width * kMm), made.material,
                                             made.name);
    return run && !run.value.empty() ? Made::Success(run.value.front()) : Made::Failure(run.error);
}

Made Move(IfcDocument& building, const json& step) {
    const auto id = PartOf(building, step);
    const auto moved = MovePart(building, id, PointOf(step, "by"));
    return moved ? Made::Success(id) : Made::Failure(moved.error);
}

Made Copy(IfcDocument& building, const json& step) {
    const auto id = PartOf(building, step);
    return CopyPart(building, id, step.contains("by") ? PointOf(step, "by") : Vec3{}, step.contains("level") ? LevelOf(building, step) : std::string());
}

/// Changes the ends, the outline and the sizes that the step names. `form` is what the part has now.
PartForm Reshaped(PartForm form, const json& step) {
    const bool isRun = !form.line.empty();
    if (!isRun && (step.contains("from") || step.contains("to") || step.contains("width"))) {
        throw std::invalid_argument("This part has no ends. Give it an \"outline\"");
    }
    if (isRun && step.contains("outline")) {
        throw std::invalid_argument("This part has no outline. Give it \"from\" and \"to\"");
    }
    for (std::size_t end = 0; isRun && end < 2; ++end) {
        const char* key = end == 0 ? "from" : "to";
        if (step.contains(key)) {
            const Vec3 at = PointOf(step, key);
            form.line[end] = {at.x, at.y, form.line[end].z};
        }
    }
    if (step.contains("outline")) {
        const double z = form.outline.front().front().z;
        form.outline = OutlineOf(step);
        for (auto& loop : form.outline) {
            for (auto& p : loop) {
                p.z = z;
            }
        }
    }
    if (isRun) {
        form.width = Meters(step, "width", Meters(step, "thickness", form.width * kMm) * kMm);
        form.height = Meters(step, "height", form.height * kMm);
    } else {
        form.height = Meters(step, "height", Meters(step, "thickness", form.height * kMm) * kMm);
    }
    return form;
}

/// A door or a window is changed as it lies in its wall.
Made PlaceAgain(IfcDocument& building, IfcElement opening, const IfcElement& wall, const json& step) {
    auto place = PlaceIn(wall, opening);
    if (!place) {
        return Made::Failure("This opening can't be changed, because its wall is not straight");
    }
    place->offset = Meters(step, "offset", place->offset * kMm);
    place->sill = Meters(step, "sill", place->sill * kMm);
    place->width = Meters(step, "width", place->width * kMm);
    place->height = Meters(step, "height", place->height * kMm);
    if (const auto put = PutInto(wall, opening, *place); !put) {
        return Made::Failure(put.error);
    }
    building.UpdateElement(opening);
    return Made::Success(opening.globalId);
}

Made SetShapeOf(IfcDocument& building, const std::string& id, const json& step) {
    const auto keys = {"from", "to", "outline", "width", "height", "thickness", "offset", "sill"};
    if (std::none_of(keys.begin(), keys.end(), [&](const char* key) { return step.contains(key); })) {
        return Made::Success(id);
    }
    const auto part = *building.FindElement(id);
    if (const auto wall = building.FindElement(part.hostGlobalId)) {
        return PlaceAgain(building, part, *wall, step);
    }
    auto form = FormOf(part);
    if (!form) {
        return Made::Failure("The shape of this part can't be changed");
    }
    const auto changed = ChangeForm(building, id, Reshaped(std::move(*form), step));
    return changed ? Made::Success(id) : Made::Failure(changed.error);
}

Made Set(IfcDocument& building, const json& step) {
    if (const auto shaped = SetShapeOf(building, PartOf(building, step), step); !shaped) {
        return shaped;
    }
    auto part = *building.FindElement(PartOf(building, step));
    part.name = step.value("name", part.name);
    part.materialName = step.value("material", part.materialName);
    return building.UpdateElement(part) ? Made::Success(part.globalId) : Made::Failure("The part could not be changed");
}

Made Delete(IfcDocument& building, const json& step) {
    if (step.contains("level")) {
        const auto level = LevelOf(building, step);
        const auto& parts = building.Elements();
        if (std::any_of(parts.begin(), parts.end(), [&](const auto& each) { return each.levelGlobalId == level; })) {
            return Made::Failure("The level still has parts");
        }
        return building.RemoveLevel(level) ? Made::Success(level) : Made::Failure("The level could not be deleted");
    }
    const auto id = PartOf(building, step);
    return building.RemoveElement(id) ? Made::Success(id) : Made::Failure("The part could not be deleted");
}

Made LeadBelow(IfcDocument& building, const json& step) {
    const auto id = step.value("collision", std::string());
    return building.AutoFixClash(id) ? Made::Success(id) : Made::Failure("There is no such collision, or no duct or pipe fits below the other part");
}

const std::map<std::string, Step>& Steps() {
    static const std::map<std::string, Step> steps{{"level", AddLevel},   {"wall", AddWall},       {"door", AddOpening}, {"window", AddOpening}, {"floor", AddArea},
                                                   {"roof", AddArea},     {"room", AddArea},       {"column", AddColumn}, {"footing", AddColumn}, {"beam", AddBeam},
                                                   {"stair", AddStair},   {"duct", AddRun},        {"pipe", AddRun},     {"move", Move},         {"copy", Copy},
                                                   {"set", Set},          {"delete", Delete},      {"lead_below", LeadBelow}};
    return steps;
}

/// The checks that need nothing but the building, and the tools of the BIM server that carry them out
const std::map<std::string, std::string>& Tools() {
    static const std::map<std::string, std::string> tools{{"collisions", "bim_detect_clashes"},
                                                          {"model", "bim_audit_model"},
                                                          {"footing_loads", "bim_column_load_takedown"},
                                                          {"columns", "bim_column_axial_check"},
                                                          {"concrete", "bim_concrete_pour_estimate"},
                                                          {"steel", "bim_steel_tonnage"},
                                                          {"carbon", "bim_material_carbon_takeoff"},
                                                          {"escape_routes", "bim_egress_check"},
                                                          {"daylight", "bim_daylight_wfr_check"},
                                                          {"fresh_air", "bim_check_ventilation_62_1"}};
    return tools;
}

constexpr const char* kCode = "doors_and_stairs";

std::string DoorsAndStairs(const IfcDocument& building) {
    json out = json::array();
    const auto add = [&](const auto& issues) {
        for (const auto& issue : issues) {
            out.push_back({{"id", issue.globalId}, {"pass", issue.pass}, {"message", issue.message}});
        }
    };
    add(BimCodeCompliance::CheckAdaCompliance(building));
    add(BimCodeCompliance::CheckStairCodeIbc(building));
    return out.dump();
}

} // namespace

Result<std::string> ChangeBuilding(IfcDocument& building, const std::string& stepsJson) {
    const auto steps = json::parse(stepsJson, nullptr, false);
    if (!steps.is_array() || steps.empty()) {
        return Made::Failure("The steps have to be a list with at least one step");
    }
    auto copy = building;
    json done = json::array();
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];
        const auto what = step.is_object() && step.contains("do") && step["do"].is_string() ? step["do"].get<std::string>() : std::string();
        const auto known = Steps().find(what);
        Made made = Made::Failure("\"" + what + "\" is no kind of step");
        if (known != Steps().end()) {
            try {
                made = known->second(copy, step);
            } catch (const std::invalid_argument& error) {
                made = Made::Failure(error.what());
            } catch (const json::exception&) {
                made = Made::Failure("One of the values has the wrong type");
            }
        }
        if (!made) {
            return Made::Failure("Step " + std::to_string(i + 1) + " (" + what + "): " + made.error + ". Nothing was changed");
        }
        done.push_back(made.value);
    }
    UpdateShapes(copy);
    building = std::move(copy);
    return Made::Success(done.dump());
}

std::string DescribeBuilding(const IfcDocument& building, const std::string& find) {
    json levels = json::array();
    for (const auto& level : building.Levels()) {
        levels.push_back({{"id", level.globalId}, {"name", level.name}, {"elevation", level.elevationMeters * kMm}});
    }
    json parts = json::array();
    for (const auto& part : find.empty() ? building.Elements() : BimProjectReport::SearchElements(building, find)) {
        const auto corner = [](const Vec3& p) { return json::array({p.x * kMm, p.y * kMm, p.z * kMm}); };
        json each{{"id", part.globalId},          {"name", part.name},          {"kind", KindName(part.type)}, {"level", part.levelGlobalId},
                  {"material", part.materialName}, {"min", corner(part.bounds.min)}, {"max", corner(part.bounds.max)}};
        if (!part.hostGlobalId.empty()) {
            each["in"] = part.hostGlobalId;
        }
        if (part.form && !part.form->line.empty()) {
            each["from"] = corner(part.form->line.front());
            each["to"] = corner(part.form->line.back());
            each["thickness"] = part.form->width * kMm;
        } else if (part.form) {
            for (const auto& loop : part.form->outline) {
                json points = json::array();
                for (const auto& p : loop) {
                    points.push_back(json::array({p.x * kMm, p.y * kMm}));
                }
                (each.contains("outline") ? each["holes"].emplace_back() : each["outline"]) = std::move(points);
            }
        }
        parts.push_back(std::move(each));
    }
    return json{{"name", building.ProjectName()}, {"unit", "mm"}, {"levels", levels}, {"parts", parts}}.dump(-1, ' ', false, json::error_handler_t::replace);
}

const std::vector<std::string>& BuildingChecks() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out{kCode};
        for (const auto& [name, tool] : Tools()) {
            out.push_back(name);
        }
        return out;
    }();
    return names;
}

Result<std::string> CheckBuilding(const IfcDocument& building, const std::string& check) {
    if (check == kCode) {
        return Made::Success(DoorsAndStairs(building));
    }
    const auto tool = Tools().find(check);
    if (tool == Tools().end()) {
        return Made::Failure("There is no check \"" + check + "\"");
    }
    BimMcpServer server{BimViewerSession(building)};
    const json request{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", tool->second}, {"arguments", json::object()}}}};
    const auto answer = json::parse(server.HandleJsonLine(request.dump()), nullptr, false);
    const json text = answer.is_object() ? answer.value("/result/content/0/text"_json_pointer, json()) : json();
    return text.is_string() ? Made::Success(text.get<std::string>()) : Made::Failure("The check failed");
}

} // namespace spark3d::bim
