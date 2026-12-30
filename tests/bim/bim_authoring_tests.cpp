#include "spark3d/bim/authoring.hpp"

#include <gtest/gtest.h>

using namespace spark3d::bim;

TEST(BimAuthoringTest, AuthorsWallWithValidHostedDoorAndRejectsOversizedOpening) {
    IfcDocument doc("Authoring Test");
    doc.AddLevel({"L1", "Level 1", 0.0});

    ASSERT_TRUE(BimAuthoring::AddWallBetween(
        doc, "W1", "Front Wall", "L1", {0, 0, 0}, {8, 0, 0}, 0.2, 3.0).ok);

    // Valid door inside wall
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(
        doc, "W1", "D1", "Entry Door", IfcElementType::Door, 1.0, 0.0, 1.2, 2.2).ok);

    // Oversized window must fail validation
    const auto bad = BimAuthoring::AddHostedOpening(
        doc, "W1", "WIN_BAD", "Too Wide", IfcElementType::Window, 6.0, 1.0, 3.0, 1.2);
    EXPECT_FALSE(bad.ok);
    EXPECT_EQ(doc.Elements().size(), 2u);
}

TEST(BimAuthoringTest, AuthorsMultiStoryFrameAndDetectsRoutedMepClash) {
    IfcDocument doc("Frame + MEP Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    doc.AddLevel({"L2", "Level 2", 4.0});

    ASSERT_TRUE(BimAuthoring::AddSlab(doc, "S1", "Ground Slab", "L1", 0, 0, 10, 10).ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "C1", "Col 1", "L1", "L2", 1.0, 5.0).ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(doc, "B1", "Girder 1", "L2", {1, 5, 0}, {9, 5, 0}, 0.3, 0.5, 0.0).ok);

    const auto col = doc.FindElement("C1");
    ASSERT_TRUE(col.has_value());
    EXPECT_NEAR(col->bounds.SizeZ(), 4.0, 1e-6);

    // Route 2-segment HVAC duct straight through B1 (at y=5, z=3.75)
    const auto mep = BimAuthoring::AddMepRun(
        doc, "DUCT", "L1", IfcElementType::Duct,
        {{5.0, 1.0, 3.75}, {5.0, 8.0, 3.75}, {8.0, 8.0, 3.75}}, 0.3, 0.3);
    ASSERT_TRUE(mep.ok);
    ASSERT_EQ(mep.value.size(), 2u);

    const auto clashes = doc.DetectClashes(true, 0.0);
    ASSERT_EQ(clashes.size(), 1u);
    EXPECT_EQ(clashes[0].elementAGlobalId, "B1");
    EXPECT_EQ(clashes[0].elementBGlobalId, "DUCT_SEG_1");
}

TEST(BimAuthoringTest, AuthorsRoomSpaceWithOccupancyMetadata) {
    IfcDocument doc("Space Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    ASSERT_TRUE(BimAuthoring::AddRoomSpace(doc, "RM101", "Conference Room", "L1", 0, 0, 6, 5, 3.0, 16).ok);
    const auto rm = doc.FindElement("RM101");
    ASSERT_TRUE(rm.has_value());
    EXPECT_NEAR(rm->bounds.Volume(), 90.0, 1e-6);
    EXPECT_EQ(rm->properties.at("Occupancy"), "16");
}
