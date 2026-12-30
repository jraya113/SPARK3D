#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/constraint_solver.hpp"
#include "spark3d/bim/scene_model.hpp"

using namespace spark3d::bim;

TEST(Phase1Tests, TrimJoinWallsToCleanLCorner) {
    IfcDocument doc("TR Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    ASSERT_TRUE(BimAuthoring::AddWallBetween(doc, "W1", "South", "L1", {0, 0, 0}, {8, 0, 0}).ok);
    ASSERT_TRUE(BimAuthoring::AddWallBetween(doc, "W2", "East", "L1", {10, 2, 0}, {10, 8, 0}).ok);

    const auto res = BimConstraintSolver::TrimJoinWallsToCorner(doc, "W1", "W2");
    ASSERT_TRUE(res.ok) << res.error;
    EXPECT_NEAR(res.value.x, 10.0, 1e-4);
    EXPECT_NEAR(res.value.y, 0.0, 1e-4);

    const auto w1 = doc.FindElement("W1");
    const auto w2 = doc.FindElement("W2");
    ASSERT_TRUE(w1.has_value() && w2.has_value());
    EXPECT_NEAR(w1->bounds.max.x, 10.1, 1e-3);
    EXPECT_NEAR(w2->bounds.min.y, -0.1, 1e-3);
}

TEST(Phase1Tests, EqualSpacingConstraintDistributesElements) {
    IfcDocument doc("EQ Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    doc.AddLevel({"L2", "Level 2", 3.6});
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "C1", "C1", "L1", "L2", 0.0, 0.0).ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "C2", "C2", "L1", "L2", 2.0, 0.0).ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "C3", "C3", "L1", "L2", 10.0, 0.0).ok);

    const auto moved = BimConstraintSolver::SolveEqualSpacing(doc, {"C1", "C2", "C3"}, ConstraintAxis::X);
    ASSERT_TRUE(moved.ok) << moved.error;
    EXPECT_EQ(moved.value, 1);
    EXPECT_NEAR(doc.FindElement("C2")->bounds.Center().x, 5.0, 1e-6);
}

TEST(Phase1Tests, LockedOffsetConstraintMaintainsExactDistance) {
    IfcDocument doc("Offset Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    doc.AddLevel({"L2", "Level 2", 3.6});
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "A", "A", "L1", "L2", 2.0, 0.0).ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "B", "B", "L1", "L2", 5.0, 0.0).ok);

    ASSERT_TRUE(BimConstraintSolver::ApplyLockedOffset(doc, "B", "A", ConstraintAxis::X, 6.0).ok);
    EXPECT_NEAR(doc.FindElement("B")->bounds.Center().x, 8.0, 1e-6);
}
