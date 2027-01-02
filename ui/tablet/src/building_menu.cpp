#include "building_menu.hpp"

#include <QtGlobal>

#include <algorithm>
#include <iterator>

namespace spark3d::ui::tablet {

namespace {

constexpr const char* kGroups[] = {
    QT_TRANSLATE_NOOP("TabletMenu", "Building"),
    QT_TRANSLATE_NOOP("TabletMenu", "Look"),
    QT_TRANSLATE_NOOP("TabletMenu", "On Site"),
    QT_TRANSLATE_NOOP("TabletMenu", "Parts"),
    QT_TRANSLATE_NOOP("TabletMenu", "Change"),
    QT_TRANSLATE_NOOP("TabletMenu", "Results"),
    QT_TRANSLATE_NOOP("TabletMenu", "Together"),
};

constexpr BuildingPlace kPlaces[] = {
    {"newBuildingButton", "building", kGroups[0]},
    {"openBuildingButton", "open-building", kGroups[0]},
    {"saveBuildingButton", "save-building", kGroups[0]},
    {"levelButton", "building-level", kGroups[0]},
    {"buildingPlanButton", "building-plan", kGroups[1]},
    {"showBuildingButton", "building-show", kGroups[1], QT_TRANSLATE_NOOP("TabletMenu", "Show Levels and Trades")},
    {"buildingIssuesButton", "building-issues", kGroups[2]},
    {"checkBuildingButton", "building-check", kGroups[2], QT_TRANSLATE_NOOP("TabletMenu", "Check Building")},
    {"compareBuildingButton", "building-compare", kGroups[2], QT_TRANSLATE_NOOP("TabletMenu", "Compare with Older")},
    {"locationButton", "building-location", kGroups[2]},
    {"terrainButton", "building-terrain", kGroups[2]},
    {"propertyLineButton", "building-property-line", kGroups[2]},
    {"buildingWallButton", "building-wall", kGroups[3]},
    {"openingButton", "building-opening", kGroups[3]},
    {"floorButton", "building-floor", kGroups[3]},
    {"slopedRoofButton", "building-roof", kGroups[3]},
    {"columnButton", "building-column", kGroups[3]},
    {"buildingBeamButton", "building-beam", kGroups[3]},
    {"stairButton", "building-stair", kGroups[3]},
    {"rampButton", "building-ramp", kGroups[3]},
    {"railingButton", "building-railing", kGroups[3]},
    {"glassWallButton", "building-glass-wall", kGroups[3]},
    {"ductButton", "building-duct", kGroups[3]},
    {"equipmentButton", "building-equipment", kGroups[3]},
    {"placedPartButton", "building-place-part", kGroups[3], QT_TRANSLATE_NOOP("TabletMenu", "Part from File")},
    {"buildingTypesButton", "building-types", kGroups[3], QT_TRANSLATE_NOOP("TabletMenu", "Types of Parts")},
    {"editBuildingPartButton", "building-edit", kGroups[4]},
    {"moveBuildingPartButton", "building-move", kGroups[4]},
    {"copyBuildingPartButton", "building-copy", kGroups[4]},
    {"deleteBuildingPartButton", "delete", kGroups[4]},
    {"buildingDrawingButton", "building-drawing", kGroups[5]},
    {"schedulesButton", "building-schedules", kGroups[5]},
    {"energyButton", "building-energy", kGroups[5]},
    {"buildingStressButton", "building-stress", kGroups[5], QT_TRANSLATE_NOOP("TabletMenu", "Stress in Building")},
    {"frameCheckButton", "building-frame", kGroups[5]},
    {"reinforcementButton", "building-reinforcement", kGroups[5]},
    {"steelJointButton", "building-joint", kGroups[5]},
    {"runSizesButton", "building-sizes", kGroups[5], QT_TRANSLATE_NOOP("TabletMenu", "Duct and Pipe Sizes")},
    {"circuitsButton", "building-circuits", kGroups[5]},
    {"collisionsButton", "building-collisions", kGroups[6]},
    {"linkedBuildingsButton", "building-links", kGroups[6]},
    {"designOptionsButton", "building-options", kGroups[6]},
    {"workTogetherButton", "building-team", kGroups[6]},
    {"requirementsButton", "building-requirements", kGroups[6]},
    // A tablet starts no other programs.
    {"openInOtherButton", "", nullptr},
    {"openBuildingInInstructorButton", "", nullptr},
};

} // namespace

const BuildingPlace* BuildingPlaceOf(std::string_view command) {
    const auto it = std::find_if(std::begin(kPlaces), std::end(kPlaces), [command](const BuildingPlace& place) { return place.command == command; });
    return it == std::end(kPlaces) ? nullptr : it;
}

std::span<const char* const> BuildingGroups() { return kGroups; }

} // namespace spark3d::ui::tablet
