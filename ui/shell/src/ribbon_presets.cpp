#include "spark3d/ui/shell/ribbon_presets.hpp"

#include <algorithm>
#include <map>

namespace spark3d::ui::shell {

namespace {

constexpr std::string_view kSheetMetal = "Sheet Metal";
constexpr std::string_view kBuilding = "Building";
using Names = std::vector<std::string_view>;

/// Whole tabs or panels that a trade does without.
const Names& LeftOutBy(Trade trade) {
    static const std::map<Trade, Names> kLeftOut{
        {Trade::General, {}},
        {Trade::Mechanical, {"3D Model/Freeform", "3D Model/Plastic Part", "3D Model/3D Printing", "Manage/Mesh", "Manage/Scan"}},
        {Trade::SheetMetal,
         {"3D Model/Freeform", "3D Model/Plastic Part", "3D Model/3D Printing", "3D Model/Surface", "Design/Mold", "Design/Power Transmission",
          "Design/Spring", "Manage/Mesh", "Manage/Scan"}},
        {Trade::Printing, {"3D Model/Surface", "Sheet Metal", "Design/Frame", "Design/Mold", "Design/Pipe and Cable"}},
        {Trade::Aerospace, {"3D Model/Plastic Part", "Design/Mold", "Manage/Scan"}},
        {Trade::Building,
         {"3D Model/Plastic Part", "3D Model/3D Printing", "Sheet Metal", "Design/Mold", "Design/Power Transmission", "Design/Spring"}},
    };
    return kLeftOut.at(trade);
}

/// What the level Simple shows of these tabs. An empty list of buttons shows the whole panel, and a tab
/// without panels is hidden. Naming what is shown keeps later commands out of it.
const std::map<std::string_view, std::map<std::string_view, Names>>& SimpleTabs() {
    static const std::map<std::string_view, std::map<std::string_view, Names>> kTabs{
        {"3D Model",
         {{"Sketch", {"startSketchButton"}},
          {"Primitives", {}},
          {"Create", {"extrudeButton", "revolveButton"}},
          {"Modify", {"holeButton", "pressPullButton", "filletButton", "chamferButton", "shellButton"}},
          {"Bodies", {"combineButton", "moveBodyButton"}},
          {"Pattern", {"rectangularPatternButton", "circularPatternButton", "mirrorButton"}}}},
        {"Sketch", {{"Sketch", {}}, {"Create", {}}, {"Modify", {}}, {"Pattern", {}}, {"Constrain", {}}, {"Exit", {}}}},
        {kSheetMetal, {}},
        {"Assemble",
         {{"Component", {"placeButton", "createPartButton", "editInPlaceButton", "openPartButton", "returnToAssemblyButton"}},
          {"Position", {}},
          {"Relationships", {"assembleButton", "constrainButton", "jointButton"}},
          {"Inspect", {"explodeButton", "interferenceButton"}},
          {"Manage", {"updateComponentsButton", "bomButton"}}}},
        {"Design", {}},
        {"Annotate", {}},
        {"Inspect", {{"Measure", {}}, {"3D Printing", {}}}},
        {"Manage", {{"Material", {}}, {"Units", {}}, {"Parameters", {"parametersButton"}}, {"Import", {}}, {"Export", {}}}},
        {"Environments", {{"Present", {}}}},
    };
    return kTabs;
}

/// What the level Advanced leaves out: panels, and single buttons.
const Names& LeftOutByAdvanced() {
    static const Names kLeftOut{
        "3D Model/Freeform",
        "3D Model/Plastic Part/moldedPartButton",
        "3D Model/Plastic Part/moldedElementButton",
        "3D Model/Surface/plyPatternsButton",
        "3D Model/Surface/matchSurfaceButton",
        "3D Model/Surface/healButton",
        "3D Model/Surface/controlPointsButton",
        "3D Model/Surface/unstitchButton",
        "3D Model/Surface/reverseNormalButton",
        "Assemble/Relationships/connectIMatesButton",
        "Assemble/Relationships/contactSetButton",
        "Assemble/Inspect/removalPathButton",
        "Assemble/Inspect/fastenerStackButton",
        "Assemble/Inspect/glueJointButton",
        "Design/Mold",
        "Inspect/Analysis/zebraButton",
        "Inspect/Analysis/smoothnessButton",
        "Inspect/Analysis/curvatureButton",
        "Inspect/Analysis/combButton",
        "Inspect/Analysis/reflectionButton",
        "Manage/Automation/rulesButton",
        "Manage/Automation/formsButton",
        "Manage/Automation/scriptsButton",
        "Manage/Scan",
    };
    return kLeftOut;
}

struct Place {
    std::string_view tab;
    std::string_view panel;
    std::string_view command;
    std::string_view upToPanel;
};

Place Split(std::string_view place) {
    const auto first = place.find('/');
    if (first == std::string_view::npos) {
        return {place, {}, {}, place};
    }
    const auto second = place.find('/', first + 1);
    if (second == std::string_view::npos) {
        return {place.substr(0, first), place.substr(first + 1), {}, place};
    }
    return {place.substr(0, first), place.substr(first + 1, second - first - 1), place.substr(second + 1), place.substr(0, second)};
}

bool Has(const Names& names, std::string_view name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

bool SimpleShows(Trade trade, const Place& at) {
    const auto tab = SimpleTabs().find(at.tab);
    if (tab == SimpleTabs().end() || (trade == Trade::SheetMetal && at.tab == kSheetMetal)) {
        return true;
    }
    if (trade == Trade::Printing && at.tab == "3D Model" && at.panel == "3D Printing") {
        return true;
    }
    if (at.panel.empty()) {
        return !tab->second.empty();
    }
    const auto panel = tab->second.find(at.panel);
    return panel != tab->second.end() && (at.command.empty() || panel->second.empty() || Has(panel->second, at.command));
}

int PlaceOf(const std::vector<PresetInfo>& infos, std::string_view id, int otherwise) {
    const auto found = std::find_if(infos.begin(), infos.end(), [id](const PresetInfo& info) { return id == info.id; });
    return found == infos.end() ? otherwise : static_cast<int>(found - infos.begin());
}

} // namespace

const std::vector<PresetInfo>& Trades() {
    static const std::vector<PresetInfo> kTrades{
        {"general", "General", "Every tab and panel"},
        {"mechanical", "Mechanical", "Machined parts, assemblies and machine elements"},
        {"sheet-metal", "Sheet Metal", "Bent and cut sheets, frames and pipes"},
        {"3d-printing", "3D Printing", "Printed parts, plastic parts and meshes"},
        {"aerospace", "Aerospace", "Surfaces, light structures, aircraft and rockets"},
        {"building", "Building", "Buildings with their drawings, pictures and parts"},
    };
    return kTrades;
}

const std::vector<PresetInfo>& Levels() {
    static const std::vector<PresetInfo> kLevels{
        {"simple", "Simple", "Only what most models need"},
        {"advanced", "Advanced", "All but what only specialists use"},
        {"expert", "Expert", "Every command"},
    };
    return kLevels;
}

Trade TradeFrom(std::string_view id) {
    return static_cast<Trade>(PlaceOf(Trades(), id, static_cast<int>(Trade::General)));
}

Level LevelFrom(std::string_view id) {
    return static_cast<Level>(PlaceOf(Levels(), id, static_cast<int>(Level::Expert)));
}

std::string_view FirstPartTab(Trade trade) {
    return trade == Trade::SheetMetal ? kSheetMetal
           : trade == Trade::Building ? kBuilding
                                      : "3D Model";
}

bool ShowsPlace(Trade trade, Level level, std::string_view place) {
    const Place at = Split(place);
    const auto& leftOut = LeftOutBy(trade);
    if (Has(leftOut, at.tab) || Has(leftOut, at.upToPanel)) {
        return false;
    }
    switch (level) {
    case Level::Simple: return SimpleShows(trade, at);
    case Level::Advanced: return !Has(LeftOutByAdvanced(), at.upToPanel) && !Has(LeftOutByAdvanced(), place);
    case Level::Expert: return true;
    }
    return true;
}

std::vector<std::string> NamedPlaces() {
    std::vector<std::string> all;
    for (std::size_t i = 0; i < Trades().size(); ++i) {
        const auto& names = LeftOutBy(static_cast<Trade>(i));
        all.insert(all.end(), names.begin(), names.end());
    }
    all.insert(all.end(), LeftOutByAdvanced().begin(), LeftOutByAdvanced().end());
    for (const auto& [tab, panels] : SimpleTabs()) {
        all.emplace_back(tab);
        for (const auto& [panel, commands] : panels) {
            const std::string place = std::string(tab) + "/" + std::string(panel);
            all.push_back(place);
            for (const auto command : commands) {
                all.push_back(place + "/" + std::string(command));
            }
        }
    }
    return all;
}

} // namespace spark3d::ui::shell
