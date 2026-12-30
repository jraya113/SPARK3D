#pragma once

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/rooms.hpp"
#include "spark3d/bim/stairs.hpp"

#include <gtest/gtest.h>

/// A house of 10 by 6 m on two levels, 3 m each, with cavity walls of 300 mm whose lines lie in their middle
inline spark3d::bim::IfcDocument SampleHouse() {
    using namespace spark3d::bim;
    auto house = EmptyBuilding("House", 2, 3.0);
    IfcFamilyType cavity;
    cavity.typeId = "TYPE_CAVITY";
    cavity.familyName = "Wall";
    cavity.typeName = "Cavity wall";
    cavity.category = IfcElementType::Wall;
    SetLayers(cavity, {{"Gypsum Plaster", 0.02}, {"Brick, Fired Clay", 0.15}, {"Mineral Wool", 0.13}});
    house.AddFamilyType(cavity);
    const std::vector<Vec3> corners{{0, 0, 0}, {10, 0, 0}, {10, 6, 0}, {0, 6, 0}};
    std::vector<std::string> walls;
    for (int level = 1; level <= 2; ++level) {
        const std::string place = "LVL_" + std::to_string(level);
        for (std::size_t i = 0; i < 4; ++i) {
            walls.push_back("WALL_" + std::to_string(level) + std::to_string(i + 1));
            EXPECT_TRUE(BimAuthoring::AddWallBetween(house, walls.back(), walls.back(), place, corners[i], corners[(i + 1) % 4], 0.3, 2.8, "Brick"));
        }
        // The floors end at the outer faces of the walls.
        EXPECT_TRUE(BimAuthoring::AddSlab(house, "SLAB_" + std::to_string(level), "Floor", place, -0.15, -0.15, 10.15, 6.15, 0.2, "Concrete C30"));
    }
    EXPECT_TRUE(ApplyType(house, walls, cavity.typeId));
    EXPECT_TRUE(BimAuthoring::AddWallBetween(house, "WALL_IN", "Partition", "LVL_1", {4, 0, 0}, {4, 6, 0}, 0.1, 2.8, "Gypsum"));
    UpdateShapes(house);
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(house, "WALL_11", "DOOR_1", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1));
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(house, "WALL_IN", "DOOR_2", "Door", IfcElementType::Door, 1.5, 0.0, 0.8, 2.1));
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(house, "WALL_11", "WINDOW_1", "Window", IfcElementType::Window, 6.0, 0.9, 2.0, 1.2));
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(house, "WALL_13", "WINDOW_2", "Window", IfcElementType::Window, 2.0, 0.9, 1.0, 1.2));
    house.AddGridLine({"A", {0, 0, 0}, {0, 6, 0}});
    house.AddGridLine({"B", {10, 0, 0}, {10, 6, 0}});
    house.AddGridLine({"1", {0, 0, 0}, {10, 0, 0}});
    StairWish stair;
    stair.plan = StairPlan::Half;
    stair.start = {6.0, 2.0, 0.0};
    stair.degrees = 0.0;
    stair.width = 1.0;
    EXPECT_TRUE(AddStairs(house, "STAIR_1", "Stair", "LVL_1", "LVL_2", stair, "Wood"));
    UpdateShapes(house);
    EXPECT_TRUE(AddRoomAround(house, "ROOM_1", "Kitchen", "LVL_1", {2, 3, 0}, 2.6));
    EXPECT_TRUE(AddRoomAround(house, "ROOM_2", "Living room", "LVL_1", {7, 1, 0}, 2.6));
    const auto edge = OuterEdgeOf(house, "LVL_2");
    EXPECT_TRUE(AddSlopedRoof(house, "ROOF_1", "Roof", "LVL_2", {edge, SlopesFor(edge, RoofKind::Gable, 35.0), 0.5, 0.25, 2.8}, "Wood"));
    EXPECT_TRUE(AttachWalls(house, "ROOF_1"));
    UpdateShapes(house);
    return house;
}
