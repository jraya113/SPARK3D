// Pointing at places in the plan, and moving, turning and copying several parts
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/plan_snap.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace spark3d::bim;

namespace {

constexpr double kReach = 0.2;
constexpr double kStep = 0.1;

void ExpectAt(const SnapPoint& found, double x, double y, SnapKind kind) {
    EXPECT_NEAR(found.at.x, x, 1e-9);
    EXPECT_NEAR(found.at.y, y, 1e-9);
    EXPECT_EQ(found.kind, kind);
}

/// Two walls: from 0,0 to 6,0 and from 3,-2 to 3,4, and a door in the first
IfcDocument Cross() {
    auto doc = EmptyBuilding("House", 2);
    EXPECT_TRUE(BimAuthoring::AddWallBetween(doc, "W1", "Wall 1", "LVL_1", {0, 0, 0}, {6, 0, 0}, 0.2, 2.8, "Brick").ok);
    EXPECT_TRUE(BimAuthoring::AddWallBetween(doc, "W2", "Wall 2", "LVL_1", {3, -2, 0}, {3, 4, 0}, 0.2, 2.8, "Brick").ok);
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(doc, "W1", "D1", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1).ok);
    UpdateShapes(doc);
    return doc;
}

} // namespace

TEST(PlanSnapTest, FindsWhatIsThere) {
    const PlanSnap snap(Cross(), "LVL_1");
    ExpectAt(snap.Find({6.1, 0.15, 5}, kReach, kStep), 6, 0, SnapKind::End);
    ExpectAt(snap.Find({3.05, 0.02, 0}, kReach, kStep), 3, 0, SnapKind::Crossing);
    ExpectAt(snap.Find({3.02, 1.05, 0}, 0.06, kStep), 3, 1, SnapKind::Middle);
    ExpectAt(snap.Find({4.52, 0.05, 0}, 0.1, kStep), 4.5, 0, SnapKind::OnLine);
    ExpectAt(snap.Find({8.04, 2.52, 0}, kReach, kStep), 8, 2.5, SnapKind::None);
    EXPECT_NEAR(PlanSnap(Cross(), "LVL_2").Find({6.1, 0.15, 0}, kReach, kStep).at.z, 3.0, 1e-9);
    ExpectAt(PlanSnap(Cross(), "LVL_2").Find({6.1, 0.14, 0}, kReach, kStep), 6.1, 0.1, SnapKind::None);
}

TEST(PlanSnapTest, KeepsLinesStraight) {
    const PlanSnap snap(Cross(), "LVL_1");
    const Vec3 from{10, 1, 0};
    ExpectAt(snap.Find({14.03, 1.1, 0}, kReach, kStep, from), 14, 1, SnapKind::Straight);
    const auto slanted = snap.Find({12.0, 3.1, 0}, kReach, kStep, from);
    EXPECT_EQ(slanted.kind, SnapKind::Straight);
    EXPECT_NEAR(slanted.at.x - 10.0, slanted.at.y - 1.0, 1e-9);
    // In line with the end of a wall at the same time
    const auto both = snap.Find({10.1, 4.1, 0}, kReach, kStep, from);
    ExpectAt(both, 10, 4, SnapKind::Straight);
    EXPECT_EQ(both.helpers.size(), 2U);
    // Straight up to a wall
    ExpectAt(snap.Find({3.1, 1.6, 0}, kReach, kStep, Vec3{7, 1.7, 0}), 3, 1.7, SnapKind::OnLine);
    // Any other direction gets a round length
    const auto free = snap.Find({14.0, 2.7, 0}, kReach, kStep, from);
    EXPECT_NEAR(std::hypot(free.at.x - 10.0, free.at.y - 1.0), 4.3, 1e-9);
    EXPECT_NEAR(AtLength(from, {13, 5, 0}, 10.0).y, 9.0, 1e-9);
}

TEST(PlanSnapTest, AxesAndLeftOutParts) {
    auto doc = Cross();
    doc.AddGridLine({"A", {20, -5, 0}, {20, 5, 0}});
    doc.AddGridLine({"1", {15, 2, 0}, {25, 2, 0}});
    ExpectAt(PlanSnap(doc, "LVL_1").Find({20.1, 2.1, 0}, kReach, kStep), 20, 2, SnapKind::Crossing);
    EXPECT_EQ(PlanSnap(doc, "LVL_1", {"W1", "W2"}).Find({6.1, 0.1, 0}, kReach, kStep).kind, SnapKind::None);
}

TEST(SeveralPartsTest, AreMovedTogether) {
    auto doc = Cross();
    ASSERT_TRUE(MoveParts(doc, {"W1", "D1", "W2"}, {1, 2, 0}).ok);
    EXPECT_NEAR(doc.FindElement("D1")->bounds.min.x, 2.0, 1e-9) << "once, with its wall";
    EXPECT_NEAR(doc.FindElement("W2")->bounds.min.y, 0.0, 1e-9);
    const auto before = doc;
    EXPECT_FALSE(MoveParts(doc, {"W2", "D1"}, {0, 1, 0}).ok) << "the door would leave its wall";
    EXPECT_NEAR(doc.FindElement("W2")->bounds.min.y, 0.0, 1e-9) << "nothing moved";
}

TEST(SeveralPartsTest, AreTurned) {
    auto doc = Cross();
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "C1", "Column", "LVL_1", "LVL_2", 5.0, 0.0, 0.3, "Concrete").ok);
    const double volume = SolidVolume(*doc.FindElement("W1"));
    ASSERT_TRUE(TurnParts(doc, {"W1", "D1", "C1"}, {0, 0, 0}, 90.0).ok);
    UpdateShapes(doc);
    EXPECT_NEAR(doc.FindElement("W1")->bounds.max.y, 6.0, 1e-9);
    EXPECT_NEAR(doc.FindElement("D1")->bounds.min.y, 1.0, 1e-9);
    EXPECT_NEAR(doc.FindElement("C1")->bounds.Center().y, 5.0, 1e-9);
    EXPECT_TRUE(IsPlainBox(*doc.FindElement("C1")));
    EXPECT_NEAR(SolidVolume(*doc.FindElement("W1")), volume, 1e-9);
    ASSERT_TRUE(TurnParts(doc, {"C1"}, doc.FindElement("C1")->bounds.Center(), 45.0).ok);
    EXPECT_NEAR(doc.FindElement("C1")->bounds.SizeX(), 0.3 * std::sqrt(2.0), 1e-9);
    EXPECT_FALSE(TurnParts(doc, {"D1"}, {}, 30.0).ok);
    ASSERT_TRUE(BimAuthoring::AddStair(doc, "S", "Stair", "LVL_1", "LVL_2", 10, 0, 1.2, 4.0, 16, "Concrete").ok);
    const double stair = SolidVolume(*doc.FindElement("S"));
    ASSERT_TRUE(TurnParts(doc, {"S"}, {10, 0, 0}, 30.0).ok);
    EXPECT_NEAR(SolidVolume(*doc.FindElement("S")), stair, 1e-9);
}

TEST(SeveralPartsTest, AreCopiedInRows) {
    auto doc = Cross();
    const auto made = CopyParts(doc, {"W1", "D1"}, {{0, 5, 0}, 2, {10, 0, 0}, 2});
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_EQ(made.value.size(), 5U) << "2 rows of 3 walls, without the first one";
    EXPECT_EQ(doc.Elements().size(), 3U + 5U * 2U);
    EXPECT_NEAR(doc.FindElement(made.value.back())->bounds.min.x, 10.0, 1e-9);
    EXPECT_NEAR(doc.FindElement(made.value.back())->bounds.Center().y, 10.0, 1e-9);
    const auto up = CopyParts(doc, {"W1"}, {}, "LVL_2");
    ASSERT_TRUE(up.ok);
    EXPECT_NEAR(doc.FindElement(up.value.front())->bounds.min.z, 3.0, 1e-9);
}

TEST(SeveralPartsTest, ATiedTopFollowsItsLevel) {
    auto doc = Cross();
    auto wall = *doc.FindElement("W2");
    TieTop(wall, "LVL_2");
    doc.UpdateElement(wall);
    BimConstraints::AdjustLevelElevation(doc, "LVL_2", 3.5);
    UpdateShapes(doc);
    EXPECT_NEAR(doc.FindElement("W2")->bounds.max.z, 3.3, 1e-9);
    EXPECT_NEAR(doc.FindElement("W1")->bounds.max.z, 2.8, 1e-9);
    BimConstraints::AdjustLevelElevation(doc, "LVL_1", 0.5);
    EXPECT_NEAR(doc.FindElement("W2")->bounds.max.z, 3.3, 1e-9);
    EXPECT_NEAR(doc.FindElement("W2")->bounds.min.z, 0.5, 1e-9);
    EXPECT_NEAR(doc.FindElement("W1")->bounds.max.z, 3.3, 1e-9);
    const auto read = IfcDocument::ParseIfc4(doc.SerializeIfc4().value);
    ASSERT_TRUE(read.ok);
    EXPECT_EQ(TopLevelOf(*read.value.FindElement("W2")), "LVL_2");
}

namespace {

/// A room of 6 x 4 m with a wall inside at x = 2, and a door in the first wall
IfcDocument Room() {
    auto doc = EmptyBuilding("House", 1);
    const std::vector<Vec3> corners{{0, 0, 0}, {6, 0, 0}, {6, 4, 0}, {0, 4, 0}};
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_TRUE(BimAuthoring::AddWallBetween(doc, "W" + std::to_string(i + 1), "Wall", "LVL_1", corners[i], corners[(i + 1) % 4], 0.2, 2.8, "Brick").ok);
    }
    EXPECT_TRUE(BimAuthoring::AddWallBetween(doc, "IN", "Inside", "LVL_1", {2, 0, 0}, {2, 4, 0}, 0.1, 2.8, "Brick").ok);
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(doc, "W1", "D1", "Door", IfcElementType::Door, 4.0, 0.0, 0.9, 2.1).ok);
    UpdateShapes(doc);
    return doc;
}

std::vector<Vec3> LineOf(const IfcDocument& doc, const char* id) {
    return FormOf(*doc.FindElement(id))->line;
}

} // namespace

TEST(SeveralPartsTest, JoinedWallsStretchWhenOneIsMoved) {
    auto doc = Room();
    ASSERT_TRUE(MoveJoined(doc, {"W3"}, {0, 1, 0}).ok);
    UpdateShapes(doc);
    EXPECT_NEAR(LineOf(doc, "W2")[1].y, 5.0, 1e-9);
    EXPECT_NEAR(LineOf(doc, "W4")[0].y, 5.0, 1e-9);
    EXPECT_NEAR(LineOf(doc, "IN")[1].y, 5.0, 1e-9) << "it ends at the side of the moved one";
    EXPECT_NEAR(LineOf(doc, "IN")[0].y, 0.0, 1e-9);
    EXPECT_NEAR(doc.FindElement("D1")->bounds.min.x, 4.0, 1e-9);
    ASSERT_TRUE(MoveJoined(doc, {"W2"}, {-1, 0, 0}).ok);
    EXPECT_NEAR(LineOf(doc, "W1")[1].x, 5.0, 1e-9);
    const auto before = doc.Elements();
    EXPECT_FALSE(MoveJoined(doc, {"W2"}, {-2, 0, 0}).ok) << "no room for the door";
    EXPECT_EQ(doc.Elements(), before);
}

TEST(SeveralPartsTest, AnEndTakesTheJoinedEndAlong) {
    auto doc = Room();
    ASSERT_TRUE(MoveEnd(doc, "W2", 1, {7, 5, 0}).ok);
    EXPECT_NEAR(LineOf(doc, "W3")[0].x, 7.0, 1e-9);
    EXPECT_NEAR(LineOf(doc, "W3")[0].y, 5.0, 1e-9);
    EXPECT_NEAR(LineOf(doc, "W2")[0].x, 6.0, 1e-9);
    EXPECT_FALSE(MoveEnd(doc, "D1", 0, {}).ok);
    EXPECT_FALSE(MoveEnd(doc, "W2", 0, LineOf(doc, "W2")[1]).ok) << "no length is left";
}
