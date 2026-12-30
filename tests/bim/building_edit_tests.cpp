// Buildings inside a SPARK3D document: what a record keeps, and moving and copying parts.
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace spark3d::bim;

TEST(BuildingEditTest, ARecordKeepsEveryPart) {
    for (const auto& building : {BimViewerSession::BuildDemoOfficeBuilding(), BimViewerSession::BuildGableHouseTemplate(), BimViewerSession::BuildTowerTemplate(3)}) {
        const auto text = building.SerializeIfc4();
        ASSERT_TRUE(text) << text.error;
        const auto back = IfcDocument::ParseIfc4(text.value);
        ASSERT_TRUE(back) << back.error;
        EXPECT_EQ(back.value.ProjectName(), building.ProjectName());
        EXPECT_EQ(back.value.GridLines().size(), building.GridLines().size());
        EXPECT_EQ(back.value.FamilyTypes().size(), building.FamilyTypes().size());
        ASSERT_EQ(back.value.Levels().size(), building.Levels().size());
        for (std::size_t i = 0; i < building.Levels().size(); ++i) {
            EXPECT_EQ(back.value.Levels()[i].globalId, building.Levels()[i].globalId);
        }
        ASSERT_EQ(back.value.Elements().size(), building.Elements().size());
        for (const auto& part : building.Elements()) {
            const auto same = back.value.FindElement(part.globalId);
            ASSERT_TRUE(same) << part.globalId;
            EXPECT_EQ(same->name, part.name);
            EXPECT_EQ(same->type, part.type) << part.globalId;
            EXPECT_EQ(same->discipline, part.discipline) << part.globalId;
            EXPECT_EQ(same->levelGlobalId, part.levelGlobalId) << part.globalId;
            EXPECT_EQ(same->hostGlobalId, part.hostGlobalId) << part.globalId;
            EXPECT_EQ(same->materialName, part.materialName) << part.globalId;
            EXPECT_EQ(same->familyTypeId, part.familyTypeId) << part.globalId;
            EXPECT_EQ(same->phase, part.phase) << part.globalId;
            EXPECT_EQ(same->properties, part.properties) << part.globalId;
            EXPECT_NEAR(SolidVolume(*same), SolidVolume(part), 1e-3 * std::max(1.0, SolidVolume(part))) << part.globalId;
            EXPECT_NEAR(same->bounds.min.z, part.bounds.min.z, 1e-5) << part.globalId;
        }
        const auto again = back.value.SerializeIfc4();
        ASSERT_TRUE(again);
        EXPECT_EQ(IfcDocument::ParseIfc4(again.value).value.Elements().size(), building.Elements().size());
    }
}

TEST(BuildingEditTest, ASlantedWallKeepsItsDirection) {
    auto building = EmptyBuilding("House");
    ASSERT_TRUE(BimAuthoring::AddWallBetween(building, "W", "Wall", "LVL_1", {0, 0, 0}, {3, 4, 0}, 0.2, 3.0));
    const auto wall = *building.FindElement("W");
    EXPECT_NEAR(SolidVolume(wall), 5.0 * 0.2 * 3.0, 1e-9);
    EXPECT_NEAR(wall.bounds.SizeX(), 3.0 + 0.2 * 0.8, 1e-9);
    EXPECT_NEAR(wall.bounds.SizeY(), 4.0 + 0.2 * 0.6, 1e-9);
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(building, "W", "D", "Door", IfcElementType::Door, 1, 0, 0.9, 2.1));
    const auto text = building.SerializeIfc4();
    ASSERT_TRUE(text);
    const auto back = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(back) << back.error;
    EXPECT_NEAR(SolidVolume(*back.value.FindElement("W")), 3.0 - 0.9 * 2.1 * 0.2, 1e-6) << "without the door";
}

TEST(BuildingEditTest, OpeningsGoAlongWithTheirWall) {
    auto building = EmptyBuilding("House", 2, 3.0);
    ASSERT_TRUE(BimAuthoring::AddWallBetween(building, "W", "Wall", "LVL_1", {0, 0, 0}, {6, 0, 0}, 0.2, 2.8));
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(building, "W", "D", "Door", IfcElementType::Door, 1, 0, 0.9, 2.1));
    ASSERT_TRUE(MovePart(building, "W", {0, 2, 0}));
    EXPECT_NEAR(building.FindElement("D")->bounds.Center().y, 2.0, 1e-9);
    EXPECT_FALSE(MovePart(building, "D", {10, 0, 0})) << "out of its wall";
    EXPECT_TRUE(MovePart(building, "D", {0.5, 0, 0}));

    const auto copy = CopyPart(building, "W", {0, 1, 0}, "LVL_2");
    ASSERT_TRUE(copy) << copy.error;
    const auto wall = *building.FindElement(copy.value);
    EXPECT_NEAR(wall.bounds.min.z, 3.0, 1e-9);
    EXPECT_EQ(wall.levelGlobalId, "LVL_2");
    EXPECT_EQ(building.Elements().size(), 4U);
    EXPECT_EQ(building.Elements().back().hostGlobalId, copy.value);
    EXPECT_FALSE(CopyPart(building, "nothing", {}));
}

} // namespace
