// Several people in one building
#include "sample_house.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>

using namespace spark3d::bim;

namespace {

/// As it comes back from a file
IfcDocument Saved(const IfcDocument& building) {
    const auto text = building.SerializeIfc4();
    EXPECT_TRUE(text) << text.error;
    auto read = IfcDocument::ParseIfc4(text.value);
    EXPECT_TRUE(read) << read.error;
    return read.value;
}

IfcElement& Part(IfcDocument& building, const std::string& id) {
    auto& parts = building.EditElements();
    const auto found = std::find_if(parts.begin(), parts.end(), [&](const auto& each) { return each.globalId == id; });
    EXPECT_NE(found, parts.end()) << id;
    return *found;
}

} // namespace

TEST(SharedBuilding, TwoPeopleChangeDifferentLevels) {
    const auto base = Saved(SampleHouse());
    auto mine = base;
    auto theirs = base;
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(mine, "WALL_12", "WINDOW_ADA", "Window", IfcElementType::Window, 2.0, 0.9, 1.0, 1.2));
    Part(mine, "SLAB_1").materialName = "Timber";
    ASSERT_TRUE(BimAuthoring::AddWallBetween(theirs, "WALL_BEN", "Wall", "LVL_2", {5, 0, 3}, {5, 6, 3}, 0.1, 2.8, "Gypsum"));
    ASSERT_TRUE(theirs.RemoveElement("WALL_23"));
    UpdateShapes(mine);
    UpdateShapes(theirs);
    const auto merged = MergeBuildings(base, Saved(mine), Saved(theirs));
    EXPECT_TRUE(merged.conflicts.empty()) << merged.conflicts.front().id << ' ' << merged.conflicts.front().what;
    EXPECT_EQ(merged.sent, 2);
    EXPECT_EQ(merged.received, 2);
    EXPECT_TRUE(merged.building.FindElement("WINDOW_ADA"));
    EXPECT_EQ(merged.building.FindElement("SLAB_1")->materialName, "Timber");
    EXPECT_TRUE(merged.building.FindElement("WALL_BEN"));
    EXPECT_FALSE(merged.building.FindElement("WALL_23"));
    // Nothing is new any more when both have it.
    const auto again = MergeBuildings(Saved(merged.building), Saved(merged.building), Saved(merged.building));
    EXPECT_EQ(again.sent + again.received, 0);
    EXPECT_EQ(again.building.Elements().size(), merged.building.Elements().size());
}

TEST(SharedBuilding, TheSamePartCanGetDifferentChanges) {
    const auto base = Saved(SampleHouse());
    auto mine = base;
    auto theirs = base;
    Part(mine, "WALL_IN").materialName = "Brick";
    Part(mine, "WALL_IN").properties["FireRating"] = "F30";
    ASSERT_TRUE(MoveParts(theirs, {"WALL_IN"}, {1.0, 0.0, 0.0}));
    UpdateShapes(theirs);
    Part(theirs, "WALL_IN").properties["Note"] = "Checked";
    const auto merged = MergeBuildings(base, mine, theirs);
    EXPECT_TRUE(merged.conflicts.empty());
    const auto wall = *merged.building.FindElement("WALL_IN");
    EXPECT_EQ(wall.materialName, "Brick");
    EXPECT_EQ(wall.properties.at("FireRating"), "F30");
    EXPECT_EQ(wall.properties.at("Note"), "Checked");
    EXPECT_NEAR(wall.form->line.front().x, 5.0, 1e-6);
    EXPECT_NEAR(merged.building.FindElement("DOOR_2")->bounds.Center().x, 5.0, 0.1); // Goes with its wall
}

TEST(SharedBuilding, ConflictsAreDecided) {
    const auto base = Saved(SampleHouse());
    auto mine = base;
    auto theirs = base;
    Part(mine, "SLAB_1").materialName = "Timber";
    Part(theirs, "SLAB_1").materialName = "Steel";
    ASSERT_TRUE(mine.RemoveElement("WALL_IN"));
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(theirs, "WALL_IN", "DOOR_BEN", "Door", IfcElementType::Door, 4.0, 0.0, 0.8, 2.1));
    const auto merged = MergeBuildings(base, mine, theirs);
    ASSERT_EQ(merged.conflicts.size(), 2U);
    const auto slab = std::find_if(merged.conflicts.begin(), merged.conflicts.end(), [](const auto& each) { return each.id == "SLAB_1"; });
    ASSERT_NE(slab, merged.conflicts.end());
    EXPECT_EQ(slab->what, "material");
    EXPECT_EQ(slab->mine, "Timber");
    EXPECT_EQ(slab->theirs, "Steel");
    EXPECT_EQ(merged.building.FindElement("SLAB_1")->materialName, "Timber");
    EXPECT_FALSE(merged.building.FindElement("WALL_IN"));
    EXPECT_FALSE(merged.building.FindElement("DOOR_BEN")); // No door without its wall
    EXPECT_EQ(merged.received, 0) << "nothing of theirs was taken";
    EXPECT_EQ(merged.sent, 4) << "the slab, and the wall without its two doors";
    const auto other = MergeBuildings(base, mine, theirs, {"SLAB_1", "WALL_IN"});
    EXPECT_EQ(other.building.FindElement("SLAB_1")->materialName, "Steel");
    EXPECT_TRUE(other.building.FindElement("WALL_IN"));
    EXPECT_TRUE(other.building.FindElement("DOOR_BEN"));
    EXPECT_EQ(other.sent, 1) << "only the door that they did not touch stays deleted";
    EXPECT_EQ(other.received, 3);
}

TEST(SharedBuilding, AMovedWallNamesBothPlaces) {
    const auto base = Saved(SampleHouse());
    auto mine = base;
    auto theirs = base;
    ASSERT_TRUE(MoveParts(mine, {"WALL_IN"}, {0.5, 0.0, 0.0}));
    ASSERT_TRUE(MoveParts(theirs, {"WALL_IN"}, {1.25, 0.0, 0.0}));
    UpdateShapes(mine);
    UpdateShapes(theirs);
    const auto merged = MergeBuildings(base, mine, theirs);
    const auto wall = std::find_if(merged.conflicts.begin(), merged.conflicts.end(), [](const auto& each) { return each.id == "WALL_IN"; });
    ASSERT_NE(wall, merged.conflicts.end());
    EXPECT_EQ(wall->what, "place or size");
    EXPECT_EQ(wall->mine.find("at "), 0U) << wall->mine; // Its size is the same
    EXPECT_EQ(wall->theirs.find("at "), 0U) << wall->theirs;
    EXPECT_NE(wall->mine, wall->theirs);
}

TEST(SharedBuilding, WhatPartsNeedStays) {
    const auto base = Saved(SampleHouse());
    auto mine = base;
    auto theirs = base;
    IfcLevel attic{"LVL_3", "Attic", 6.0};
    mine.AddLevel(attic);
    ASSERT_TRUE(BimAuthoring::AddSlab(mine, "SLAB_3", "Floor", "LVL_3", 0, 0, 10, 6, 0.2, "Concrete C30"));
    IfcFamilyType type;
    type.typeId = "TYPE_BEN";
    type.typeName = "Thin wall";
    type.category = IfcElementType::Wall;
    type.materialName = "Gypsum";
    type.defaultWidthOrThicknessM = 0.08;
    theirs.AddFamilyType(type);
    ASSERT_TRUE(ApplyType(theirs, {"WALL_IN"}, "TYPE_BEN"));
    const auto merged = MergeBuildings(base, mine, theirs);
    EXPECT_TRUE(merged.conflicts.empty());
    EXPECT_TRUE(merged.building.FindLevel("LVL_3"));
    EXPECT_NEAR(merged.building.FindElement("WALL_IN")->form->width, 0.08, 1e-6);
    // Both make a terrain, and only one is left.
    ASSERT_TRUE(SetTerrain(mine, {{{-5, -5, 0}, {15, -5, 0}, {15, 11, 1}, {-5, 11, 1}}, 1.0}));
    ASSERT_TRUE(SetTerrain(theirs, {{{-9, -9, 0}, {19, -9, 0}, {19, 15, 0}, {-9, 15, 0}}, 1.0}));
    const auto ground = MergeBuildings(base, mine, theirs);
    ASSERT_EQ(ground.conflicts.size(), 1U);
    EXPECT_EQ(std::count_if(ground.building.Elements().begin(), ground.building.Elements().end(), IsSitePart), 1);
    EXPECT_EQ(TerrainOf(ground.building), TerrainOf(mine));
}

TEST(SharedBuilding, WorkAreasBelongToOnePerson) {
    auto house = SampleHouse();
    const auto facade = AddWorkArea(house, "Facade");
    ASSERT_TRUE(facade);
    EXPECT_FALSE(AddWorkArea(house, "Facade"));
    ASSERT_TRUE(PutIntoWorkArea(house, {"WALL_11"}, facade.value));
    ASSERT_TRUE(TakeWorkArea(house, facade.value, "ben"));
    ASSERT_TRUE(TakeWorkArea(house, "LVL_2", "ada"));
    EXPECT_FALSE(TakeWorkArea(house, "LVL_2", "ben"));
    SetSharedPlace(house, SharedPlace{"abc-1", 7, 3, "ada of the office"});
    house = Saved(house);
    EXPECT_EQ(SharedPlaceOf(house), (SharedPlace{"abc-1", 7, 3, "ada of the office"}));
    const auto areas = WorkAreasOf(house);
    ASSERT_EQ(areas.size(), 3U);
    EXPECT_EQ(areas[1].takenBy, "ada");
    EXPECT_EQ(areas[2].name, "Facade");
    EXPECT_EQ(areas[2].takenBy, "ben");
    EXPECT_GE(areas[2].parts, 3); // With its door and window

    auto changed = house;
    Part(changed, "WALL_22").materialName = "Steel";
    EXPECT_EQ(ProblemOfChange(house, changed, "ada"), "");
    EXPECT_NE(ProblemOfChange(house, changed, "ben").find("ada has taken"), std::string::npos);
    changed = house;
    ASSERT_TRUE(changed.RemoveElement("WINDOW_1"));
    EXPECT_NE(ProblemOfChange(house, changed, "ada"), "");
    EXPECT_EQ(ProblemOfChange(house, changed, "ben"), "");
    changed = house;
    Part(changed, "WALL_12").materialName = "Steel"; // On a level that nobody has
    EXPECT_EQ(ProblemOfChange(house, changed, "ada") + ProblemOfChange(house, changed, "ben"), "");
    // Its joint with the wall of the facade changes, but not what the user made.
    ASSERT_TRUE(changed.RemoveElement("WALL_12"));
    UpdateShapes(changed);
    EXPECT_EQ(ProblemOfChange(house, changed, "ada"), "");

    ASSERT_TRUE(TakeWorkArea(house, "LVL_2", ""));
    EXPECT_EQ(WorkAreasOf(house)[1].takenBy, "");
    const auto file = WithoutTeam(house, true);
    EXPECT_FALSE(SharedPlaceOf(file));
    EXPECT_EQ(WorkAreasOf(file)[2].takenBy, "");
    EXPECT_FALSE(RemoveWorkArea(house, facade.value)); // Ben still has it.
    ASSERT_TRUE(TakeWorkArea(house, facade.value, ""));
    ASSERT_TRUE(RemoveWorkArea(house, facade.value));
    EXPECT_TRUE(house.FindElement("WALL_11")->systems.empty());
}

TEST(SharedBuilding, LargeBuildingsAreJoinedSoon) {
    auto base = EmptyBuilding("Large", 4, 3.0);
    for (int i = 0; i < 20000; ++i) {
        IfcElement part;
        part.globalId = "PART_" + std::to_string(i);
        part.name = part.globalId;
        part.type = IfcElementType::Column;
        part.levelGlobalId = "LVL_" + std::to_string(i % 4 + 1);
        part.bounds = {{i % 200 * 3.0, i / 200 * 3.0, 0.0}, {i % 200 * 3.0 + 0.3, i / 200 * 3.0 + 0.3, 3.0}};
        base.AddElement(part);
    }
    UpdateShapes(base);
    auto mine = base;
    auto theirs = base;
    Part(mine, "PART_5").materialName = "Timber";
    Part(theirs, "PART_19999").materialName = "Steel";
    const auto start = std::chrono::steady_clock::now();
    const auto merged = MergeBuildings(base, mine, theirs);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "20,000 parts joined in " << seconds << " s\n";
    EXPECT_EQ(merged.sent, 1);
    EXPECT_EQ(merged.received, 1);
    EXPECT_LT(seconds, 30.0);
}
