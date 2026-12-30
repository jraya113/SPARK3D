// Types with layers, and rooms that follow their walls
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/rooms.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace spark3d::bim;

namespace {

using Edges = std::vector<Vec3>;

/// Walls 200 mm thick along the lines, 3 m high
IfcDocument Walls(const std::vector<Edges>& lines) {
    auto building = EmptyBuilding("House");
    const auto level = building.Levels().front().globalId;
    int number = 0;
    for (const auto& line : lines) {
        for (std::size_t i = 1; i < line.size(); ++i) {
            const std::string name = std::to_string(++number);
            EXPECT_TRUE(BimAuthoring::AddWallBetween(building, "WALL_" + name, "Wall " + name, level, line[i - 1], line[i], 0.2, 3.0, "Masonry"));
        }
    }
    UpdateShapes(building);
    return building;
}

IfcDocument Box(double x = 6.0, double y = 4.0) {
    return Walls({{{0, 0, 0}, {x, 0, 0}, {x, y, 0}, {0, y, 0}, {0, 0, 0}}});
}

IfcFamilyType Cavity() {
    IfcFamilyType type;
    type.typeId = "TYPE_CAVITY";
    type.familyName = "Wall";
    type.typeName = "Cavity wall";
    type.category = IfcElementType::Wall;
    SetLayers(type, {{"Brick, Fired Clay", 0.1}, {"Mineral Wool", 0.1}, {"Brick, Fired Clay", 0.15}, {"Gypsum Plaster", 0.015}});
    return type;
}

double AreaOfRoom(const IfcDocument& building, const std::string& id) {
    return FootprintArea(*building.FindElement(id));
}

std::string AddRoom(IfcDocument& building, const Vec3& at) {
    const auto made = AddRoomAround(building, NewPartId(building, IfcElementType::Space), "Room", building.Levels().front().globalId, at, 2.7);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

} // namespace

TEST(BuildingTypesTest, LayersGiveTheThicknessAndTheMaterial) {
    const auto type = Cavity();
    EXPECT_NEAR(type.defaultWidthOrThicknessM, 0.365, 1e-12);
    EXPECT_EQ(type.materialName, "Brick, Fired Clay + Mineral Wool + Gypsum Plaster");
    EXPECT_TRUE(ProblemOf(type).empty());
    EXPECT_GT(HeatResistanceOf(type.layers), 2.0);
    EXPECT_EQ(HeatResistanceOf({{"Something unknown", 0.1}}), 0.0);
    auto bad = type;
    bad.layers[0].material.clear();
    EXPECT_FALSE(ProblemOf(bad).empty());
    bad = type;
    bad.category = IfcElementType::Column;
    EXPECT_FALSE(ProblemOf(bad).empty());
}

TEST(BuildingTypesTest, AChangedTypeChangesAllItsPartsAndTheLists) {
    auto building = Box();
    auto type = Cavity();
    ASSERT_TRUE(StoreType(building, type));
    ASSERT_TRUE(ApplyType(building, {"WALL_1", "WALL_2"}, type.typeId));
    UpdateShapes(building);
    EXPECT_NEAR(building.FindElement("WALL_1")->form->width, 0.365, 1e-9);
    EXPECT_NEAR(building.FindElement("WALL_3")->form->width, 0.2, 1e-9);
    EXPECT_EQ(PartsOfType(building, type.typeId), 2);

    auto layers = type.layers;
    layers[1].thickness = 0.2;
    SetLayers(type, layers);
    ASSERT_TRUE(StoreType(building, type));
    UpdateShapes(building);
    EXPECT_NEAR(building.FindElement("WALL_1")->form->width, 0.465, 1e-9);
    EXPECT_NEAR(building.FindElement("WALL_2")->form->width, 0.465, 1e-9);

    const PartAmounts amounts(building);
    const auto wall = *building.FindElement("WALL_1");
    const auto shares = amounts.SharesOf(wall);
    ASSERT_EQ(shares.size(), 4U);
    EXPECT_NEAR(shares[1].volume, amounts.VolumeOf(wall) * 0.2 / 0.465, 1e-9);
    double wool = 0.0;
    for (const auto& row : BimConstraints::ComputeMaterialCarbonTakeoff(building)) {
        wool += row.materialName == "Mineral Wool" ? row.volumeM3 : 0.0;
    }
    EXPECT_NEAR(wool, shares[1].volume + amounts.SharesOf(*building.FindElement("WALL_2"))[1].volume, 1e-9);
}

TEST(BuildingTypesTest, AFloorKeepsItsUpperSideAndADoorItsMiddle) {
    auto building = Box();
    const auto level = building.Levels().front().globalId;
    ASSERT_TRUE(BimAuthoring::AddSlab(building, "SLAB_1", "Floor 1", level, 0, 0, 6, 4, 0.25, "Concrete"));
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(building, "WALL_1", "DOOR_1", "Door 1", IfcElementType::Door, 2.0, 0.0, 0.9, 2.1));
    auto floor = *building.FindFamilyType(building.FindElement("SLAB_1")->familyTypeId);
    SetLayers(floor, {{"Birch Plywood", 0.02}, {"Concrete C30/37", 0.3}});
    ASSERT_TRUE(StoreType(building, floor));
    EXPECT_NEAR(building.FindElement("SLAB_1")->bounds.max.z, 0.0, 1e-9);
    EXPECT_NEAR(building.FindElement("SLAB_1")->bounds.min.z, -0.32, 1e-9);

    auto door = *building.FindFamilyType(building.FindElement("DOOR_1")->familyTypeId);
    door.defaultWidthOrThicknessM = 1.1;
    ASSERT_TRUE(StoreType(building, door));
    const auto place = PlaceIn(*building.FindElement("WALL_1"), *building.FindElement("DOOR_1"));
    ASSERT_TRUE(place);
    EXPECT_NEAR(place->width, 1.1, 1e-9);
    EXPECT_NEAR(place->offset, 1.9, 1e-9);

    door.defaultWidthOrThicknessM = 7.0; // Wider than the wall
    const auto before = building.Elements();
    EXPECT_FALSE(StoreType(building, door));
    EXPECT_EQ(building.Elements(), before);
    EXPECT_NEAR(building.FindFamilyType(door.typeId)->defaultWidthOrThicknessM, 1.1, 1e-12);
}

TEST(BuildingTypesTest, TypesStayWithTheirKindAndTheirParts) {
    auto building = Box();
    const auto type = Cavity();
    ASSERT_TRUE(StoreType(building, type));
    ASSERT_TRUE(BimAuthoring::AddSlab(building, "SLAB_1", "Floor 1", building.Levels().front().globalId, 0, 0, 6, 4));
    EXPECT_FALSE(ApplyType(building, {"WALL_1", "SLAB_1"}, type.typeId));
    EXPECT_NE(building.FindElement("WALL_1")->familyTypeId, type.typeId);
    ASSERT_TRUE(ApplyType(building, {"WALL_1"}, type.typeId));
    EXPECT_FALSE(RemoveType(building, type.typeId));
    building.RemoveElement("WALL_1");
    EXPECT_TRUE(RemoveType(building, type.typeId));
    EXPECT_FALSE(building.FindFamilyType(type.typeId));
}

TEST(BuildingTypesTest, NewPartsDoNotGetATypeThatWasChanged) {
    auto building = Box();
    auto type = *building.FindFamilyType(building.FindElement("WALL_1")->familyTypeId);
    type.defaultWidthOrThicknessM = 0.3;
    ASSERT_TRUE(StoreType(building, type));
    ASSERT_TRUE(BimAuthoring::AddWallBetween(building, "WALL_9", "Wall 9", building.Levels().front().globalId, {0, 9, 0}, {5, 9, 0}, 0.2, 3.0, "Masonry"));
    const auto made = *building.FindElement("WALL_9");
    EXPECT_NE(made.familyTypeId, type.typeId);
    EXPECT_NEAR(building.FindFamilyType(made.familyTypeId)->defaultWidthOrThicknessM, 0.2, 1e-12);
}

TEST(BuildingTypesTest, PartsChangedByHandGetAPlainType) {
    auto building = Box();
    const auto type = Cavity();
    ASSERT_TRUE(StoreType(building, type));
    ASSERT_TRUE(ApplyType(building, {"WALL_1", "WALL_2"}, type.typeId));
    auto form = *building.FindElement("WALL_1")->form;
    form.width = 0.25;
    ASSERT_TRUE(ChangeForm(building, "WALL_1", form));
    FitTypes(building, {"WALL_1", "WALL_2"});
    const auto now = *building.FindFamilyType(building.FindElement("WALL_1")->familyTypeId);
    EXPECT_TRUE(now.layers.empty());
    EXPECT_NEAR(now.defaultWidthOrThicknessM, 0.25, 1e-12);
    EXPECT_EQ(building.FindElement("WALL_2")->familyTypeId, type.typeId);
}

TEST(BuildingTypesTest, LayersComeBackFromAFile) {
    auto building = Box();
    const auto type = Cavity();
    ASSERT_TRUE(StoreType(building, type));
    ASSERT_TRUE(ApplyType(building, {"WALL_1"}, type.typeId));
    UpdateShapes(building);
    const auto text = building.SerializeIfc4();
    ASSERT_TRUE(text);
    EXPECT_NE(text.value.find("IFCMATERIALLAYERSET("), std::string::npos);
    EXPECT_TRUE(IfcDocument::ValidateIfc4Text(text.value));
    const auto read = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(read) << read.error;
    const auto back = read.value.FindFamilyType(type.typeId);
    ASSERT_TRUE(back);
    EXPECT_EQ(*back, type);
    EXPECT_EQ(read.value.FindElement("WALL_1")->materialName, type.materialName);
    EXPECT_EQ(read.value.FindElement("WALL_2")->materialName, "Masonry");
}

TEST(RoomsTest, ARoomFollowsItsWalls) {
    auto building = Box();
    const auto room = AddRoom(building, {1, 1, 0});
    EXPECT_NEAR(AreaOfRoom(building, room), 5.8 * 3.8, 1e-6);
    ASSERT_TRUE(MoveJoined(building, {"WALL_2"}, {2.0, 0.0, 0.0}));
    UpdateShapes(building);
    EXPECT_NEAR(AreaOfRoom(building, room), 7.8 * 3.8, 1e-6);
    EXPECT_NEAR(building.FindElement(room)->bounds.SizeZ(), 2.7, 1e-9);
}

TEST(RoomsTest, WallsDivideTheSpace) {
    // A slanted wall between two outer ones
    auto building = Walls({{{0, 0, 0}, {6, 0, 0}, {6, 4, 0}, {0, 4, 0}, {0, 0, 0}}, {{2, 0, 0}, {4, 4, 0}}});
    const double left = AreaOfRoom(building, AddRoom(building, {1, 2, 0}));
    const double right = AreaOfRoom(building, AddRoom(building, {5, 2, 0}));
    EXPECT_NEAR(left, right, 1e-6);
    EXPECT_NEAR(left + right, 5.8 * 3.8 - 3.8 * 0.2 * std::hypot(1.0, 0.5), 1e-6);
}

TEST(RoomsTest, AWallThatStandsFreeIsLeftOut) {
    auto building = Walls({{{0, 0, 0}, {6, 0, 0}, {6, 4, 0}, {0, 4, 0}, {0, 0, 0}}, {{2, 2, 0}, {4, 2, 0}}, {{20, 0, 0}, {22, 0, 0}}});
    EXPECT_NEAR(AreaOfRoom(building, AddRoom(building, {1, 1, 0})), 5.8 * 3.8 - 2.0 * 0.2, 1e-6);
    EXPECT_NEAR(AreaOfRoom(building, AddRoom(building, {1.5, 2, 0})), 5.8 * 3.8 - 2.0 * 0.2, 1e-6); // The free wall is the first one to the right.
}

TEST(RoomsTest, GapsAndWallsGiveNoRoom) {
    auto building = Walls({{{6, 0, 0}, {6, 4, 0}, {0, 4, 0}, {0, 0, 0}, {5, 0, 0}}});
    const auto level = building.Levels().front().globalId;
    EXPECT_FALSE(RoomAround(building, level, {1, 1, 0}));
    building = Box();
    EXPECT_FALSE(RoomAround(building, level, {3, 0, 0}));
    EXPECT_FALSE(RoomAround(building, level, {-3, 1, 0}));

    const auto room = AddRoom(building, {1, 1, 0});
    building.RemoveElement("WALL_1");
    UpdateShapes(building);
    EXPECT_GT(AreaOfRoom(building, room), 20.0);
    const auto issues = BimModelAudit::RunAudit(building).issues;
    EXPECT_TRUE(std::any_of(issues.begin(), issues.end(), [](const AuditIssue& each) { return each.code == "AUD-OPEN-ROOM"; }));
}

TEST(RoomsTest, ManyRoomsStayQuick) {
    std::vector<Edges> lines;
    constexpr int kRows = 30;
    for (int i = 0; i <= kRows; ++i) {
        for (int j = 0; j < kRows; ++j) {
            lines.push_back({{i * 4.0, j * 4.0, 0}, {i * 4.0, (j + 1) * 4.0, 0}});
            lines.push_back({{j * 4.0, i * 4.0, 0}, {(j + 1) * 4.0, i * 4.0, 0}});
        }
    }
    auto building = Walls(lines);
    std::vector<std::string> rooms;
    for (int i = 0; i < 20; ++i) {
        rooms.push_back(AddRoom(building, {i * 4.0 + 2.0, i * 4.0 + 2.0, 0}));
    }
    EXPECT_NEAR(AreaOfRoom(building, rooms.back()), 3.8 * 3.8, 1e-6);
    const auto start = std::chrono::steady_clock::now();
    UpdateShapes(building);
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    RecordProperty("seconds", std::to_string(time.count()));
    EXPECT_LT(time.count(), 5.0);
}
