// Animations: what they show at which time, and how the document keeps them.
#include "spark3d/document/animation.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"

#include <gtest/gtest.h>

namespace {

using namespace spark3d::document;
using Kind = AnimationAction::Kind;

DocumentSession Block() {
    DocumentSession session;
    EXPECT_TRUE(session.SetGlobalParameter("width", "10").ok);
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};
    box.formulas = {{"dx", "width"}};
    EXPECT_TRUE(session.AddFeature(box).ok);
    return session;
}

TEST(AnimationTest, ValuesFollowTheActionThatStartedLast) {
    const Animation animation{{{Kind::Parameter, "width", 10, 20, 1, 3, false},
                               {Kind::Parameter, "width", 20, 0, 5, 6, true},
                               {Kind::TurnView, {}, 0, 360, 0, 8, false}}};
    const auto at = [&](double seconds) { return *ValueAt(animation, Kind::Parameter, "width", seconds); };
    EXPECT_DOUBLE_EQ(at(0), 10); // The first action sets it from the beginning.
    EXPECT_DOUBLE_EQ(at(2), 15);
    EXPECT_DOUBLE_EQ(at(4), 20);
    EXPECT_DOUBLE_EQ(at(5.5), 10);
    EXPECT_GT(at(5.25), 15) << "it starts gently";
    EXPECT_DOUBLE_EQ(at(7), 0);
    EXPECT_FALSE(ValueAt(animation, Kind::Parameter, "height", 1));
    EXPECT_DOUBLE_EQ(DurationOf(animation), 8);
    EXPECT_DOUBLE_EQ(DurationOf({}), 0);
}

TEST(AnimationTest, ShowsACopyAndLeavesTheDocumentAlone) {
    const auto session = Block();
    const Animation animation{{{Kind::Parameter, "width", 10, 30, 0, 2, false}}};
    const auto copy = session.Copy();
    ASSERT_TRUE(ShowAt(*copy, animation, 1).ok);
    EXPECT_NEAR(copy->GetBodyVolume("body_1").value, 2000, 1e-6);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1000, 1e-6);
    const Animation wrong{{{Kind::Parameter, "height", 10, 30, 0, 2, false}}};
    EXPECT_NE(ShowAt(*copy, wrong, 1).error.find("height"), std::string::npos);
    const Animation tooSmall{{{Kind::Parameter, "width", 10, -10, 0, 2, false}}};
    EXPECT_FALSE(ShowAt(*copy, tooSmall, 2).ok);
}

TEST(AnimationTest, IsSavedAndFollowsARenamedParameter) {
    auto session = Block();
    const Animation animation{{{Kind::Parameter, "width", 10.5, 30, 0.25, 2, true}, {Kind::ZoomView, {}, 1, 2, 0, 1, false},
                               {Kind::ExplodeView, {}, 0, 100, 0, 1, false}}};
    ASSERT_TRUE(session.SetAnimation(animation).ok);
    EXPECT_FALSE(session.SetAnimation({{{Kind::TurnView, {}, 0, 1, 3, 3, false}}}).ok) << "it ends when it starts";
    EXPECT_FALSE(session.SetAnimation({{{Kind::Parameter, {}, 0, 1, 0, 3, false}}}).ok);
    EXPECT_FALSE(session.SetAnimation({{{Kind::ExplodeView, {}, -10, 100, 0, 3, false}}}).ok);
    EXPECT_EQ(session.GetAnimation(), animation);

    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state.ok) << state.error;
    DocumentSession reopened;
    ASSERT_TRUE(reopened.LoadState(state.value).ok);
    EXPECT_EQ(reopened.GetAnimation(), animation);

    ASSERT_TRUE(session.RenameGlobalParameter("width", "wide").ok);
    EXPECT_EQ(session.GetAnimation().actions[0].target, "wide");
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.GetAnimation().actions.empty());
}

TEST(AnimationTest, PartsMoveAndTurnAroundTheirMiddle) {
    const Animation animation{{{Kind::MovePart, "lid", 0, 40, 0, 2, false, 0},
                               {Kind::MovePart, "lid", 0, 10, 0, 1, false, 2},
                               {Kind::TurnPart, "lid", 0, 90, 2, 3, false, 2},
                               {Kind::ShowPart, "lid", 100, 0, 3, 5, false}}};
    const spark3d::kernel::Vec3 middle{10.0, 20.0, 5.0};
    EXPECT_FALSE(PartMotionAt(animation, "other", middle, 1));
    const auto half = PartMotionAt(animation, "lid", middle, 1);
    ASSERT_TRUE(half);
    EXPECT_NEAR(half->origin.x, 20.0, 1e-9);
    EXPECT_NEAR(half->origin.y, 0.0, 1e-9);
    EXPECT_NEAR(half->origin.z, 10.0, 1e-9);
    const auto turned = PartMotionAt(animation, "lid", middle, 4);
    ASSERT_TRUE(turned);
    EXPECT_NEAR(turned->xDir.y, 1.0, 1e-9);
    const auto center = PointIn(*turned, middle);
    EXPECT_NEAR(center.x, 50.0, 1e-9);
    EXPECT_NEAR(center.y, 20.0, 1e-9);
    EXPECT_NEAR(center.z, 15.0, 1e-9);
    EXPECT_DOUBLE_EQ(*ValueAt(animation, Kind::ShowPart, "lid", 4), 50.0);

    auto session = Block();
    ASSERT_TRUE(session.SetAnimation(animation).ok);
    EXPECT_FALSE(session.SetAnimation({{{Kind::ShowPart, "lid", 0, 120, 0, 3, false}}}).ok);
    EXPECT_FALSE(session.SetAnimation({{{Kind::MovePart, {}, 0, 1, 0, 3, false}}}).ok);
    EXPECT_FALSE(session.SetAnimation({{{Kind::TurnPart, "lid", 0, 1, 0, 3, false, 3}}}).ok);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state.ok) << state.error;
    DocumentSession reopened;
    ASSERT_TRUE(reopened.LoadState(state.value).ok);
    EXPECT_EQ(reopened.GetAnimation(), animation);
}

} // namespace
