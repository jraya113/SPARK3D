#include "request_shapes.hpp"

#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/stairs.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::bim::requests {

namespace {

/// One of the words that "key" can be
template <typename Value>
Value WordOf(const json& step, const char* key, const char* otherwise, const std::map<std::string, Value>& words) {
    const auto word = words.find(step.value(key, otherwise));
    if (word == words.end()) {
        std::string all;
        for (const auto& [name, value] : words) {
            all += (all.empty() ? "" : ", ") + name;
        }
        throw std::invalid_argument(std::string("\"") + key + "\" has to be one of: " + all);
    }
    return word->second;
}

RoofKind RoofKindOf(const json& step) {
    return WordOf<RoofKind>(step, "shape", "gable", {{"hip", RoofKind::Hip}, {"gable", RoofKind::Gable}, {"shed", RoofKind::Shed}});
}

double SlopeOf(const json& step, double otherwise) {
    const double slope = step.value("slope", otherwise);
    if (!(slope >= 1.0 && slope <= 89.0)) {
        throw std::invalid_argument("\"slope\" has to be from 1 to 89 degrees");
    }
    return slope;
}

/// The outline of the step, or the rectangle between its two corners
std::vector<std::vector<Vec3>> AreaOf(const json& step) {
    if (step.contains("outline")) {
        return OutlineOf(step);
    }
    const Vec3 a = PointOf(step, "from");
    const Vec3 b = PointOf(step, "to");
    const auto [minX, maxX] = std::minmax(a.x, b.x);
    const auto [minY, maxY] = std::minmax(a.y, b.y);
    return {{{minX, minY, 0.0}, {maxX, minY, 0.0}, {maxX, maxY, 0.0}, {minX, maxY, 0.0}}};
}

/// The "points" of the step, or its two ends, at height 0
std::vector<Vec3> WayOf(const json& step) {
    auto way = step.contains("points") ? PointsOf(step["points"], "points") : std::vector{PointOf(step, "from"), PointOf(step, "to")};
    for (auto& p : way) {
        p.z = 0.0;
    }
    return way;
}

constexpr const char* kRailingSteel = "Steel S235";

} // namespace

Made AddSlopedRoofStep(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Roof, "Wood");
    const auto level = LevelOf(building, step);
    SlopedRoof roof;
    UpdateShapes(building); // Walls of earlier steps have to be joined before they show their outer edge.
    if (step.contains("holes")) {
        return Made::Failure("A sloped roof takes no holes");
    }
    roof.outline = step.contains("outline") || step.contains("from") ? AreaOf(step).front() : OuterEdgeOf(building, level);
    if (roof.outline.empty()) {
        return Made::Failure("The walls of this level do not go all around. Give the roof an \"outline\"");
    }
    roof.slopes = SlopesFor(roof.outline, RoofKindOf(step), SlopeOf(step, 30.0));
    roof.overhang = Meters(step, "overhang", 500);
    roof.thickness = Meters(step, "thickness", 250);
    roof.lift = WallTopOn(building, level);
    auto done = AddSlopedRoof(building, made.id, made.name, level, roof, made.material);
    if (done && step.value("walls_go_up", true)) {
        static_cast<void>(AttachWalls(building, done.value)); // There may be none.
    }
    return done;
}

Made AddTurningStair(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Stair, "Concrete C30");
    const auto base = LevelOf(building, step);
    const auto top = LevelAbove(building, step, base);
    StairWish wish;
    wish.plan = WordOf<StairPlan>(step, "plan", "straight", {{"straight", StairPlan::Straight}, {"quarter", StairPlan::Quarter}, {"half", StairPlan::Half}});
    wish.turnsLeft = WordOf<bool>(step, "turn", "left", {{"left", true}, {"right", false}});
    wish.start = PointOf(step, "start");
    wish.degrees = step.value("direction", 0.0);
    wish.width = Meters(step, "width", 1200);
    wish.tread = Meters(step, "tread", 280);
    wish.steps = step.value("steps", StepsFor(building.FindLevel(top)->elevationMeters - building.FindLevel(base)->elevationMeters));
    auto done = AddStairs(building, made.id, made.name, base, top, wish, made.material);
    if (done && step.value("railings", false)) {
        if (const auto rails = AddRailingsTo(building, done.value, {}, kRailingSteel); !rails) {
            return Made::Failure(rails.error);
        }
    }
    return done;
}

Made AddRampStep(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Ramp, "Concrete C30");
    return AddRamp(building, made.id, made.name, LevelOf(building, step), WayOf(step), Meters(step, "width", 1200), Meters(step, "rise", 480), Meters(step, "thickness", 150), made.material);
}

Made AddRailingStep(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Railing, kRailingSteel);
    RailingSizes sizes;
    sizes.height = Meters(step, "height", 900);
    if (step.contains("stair")) {
        const auto both = AddRailingsTo(building, PartOf(building, step, "stair"), sizes, made.material);
        return both ? Made::Success(both.value.front()) : Made::Failure(both.error);
    }
    return AddRailing(building, made.id, made.name, LevelOf(building, step), WayOf(step), sizes, made.material);
}

Made AddCeilingStep(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::Ceiling, "Gypsum board");
    return AddCeiling(building, made.id, made.name, LevelOf(building, step), AreaOf(step), Meters(step, "height", 2500), Meters(step, "thickness", 25), made.material);
}

Made AddGlassWallStep(IfcDocument& building, const json& step) {
    const auto made = NewOf(building, step, IfcElementType::CurtainWall, "Aluminum");
    GlassWallSizes sizes;
    sizes.height = Meters(step, "height", 2800);
    sizes.depth = Meters(step, "thickness", 100);
    sizes.paneWidth = Meters(step, "pane_width", 1250);
    sizes.paneHeight = Meters(step, "pane_height", 1500);
    return AddGlassWall(building, made.id, made.name, LevelOf(building, step), PointOf(step, "from"), PointOf(step, "to"), sizes, made.material);
}

void SetSlopes(PartForm& roof, const json& step) {
    const auto sloped = std::find_if(roof.slopes.begin(), roof.slopes.end(), [](double each) { return each < 90.0; });
    const double slope = SlopeOf(step, sloped == roof.slopes.end() ? 30.0 : *sloped);
    if (step.contains("shape") || roof.slopes.size() != roof.outline.front().size()) {
        const bool hasGable = std::find(roof.slopes.begin(), roof.slopes.end(), 90.0) != roof.slopes.end();
        roof.slopes = SlopesFor(roof.outline.front(), step.contains("shape") ? RoofKindOf(step) : hasGable ? RoofKind::Gable : RoofKind::Hip, slope);
    } else if (step.contains("slope")) {
        for (auto& each : roof.slopes) {
            each = each < 90.0 ? slope : each;
        }
    }
}

} // namespace spark3d::bim::requests
