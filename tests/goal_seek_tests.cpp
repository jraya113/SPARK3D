#include "sketch_model_fixture.hpp"
#include "spark3d/document/goal_seek.hpp"

namespace spark3d::tests {
namespace {

class GoalSeekTest : public SketchModelTest {
protected:
    /// A box whose sizes are the parameters width, depth and height.
    void SetUp() override {
        body = Box(60, 40, 20);
        ASSERT_TRUE(session.SetGlobalParameters({{"width", "60"}, {"depth", "40"}, {"height", "20"}}).ok);
        const auto feature = session.ListFeatures().front().id;
        ASSERT_TRUE(session.BindFeatureParameter(feature, "dx", "width").ok);
        ASSERT_TRUE(session.BindFeatureParameter(feature, "dy", "depth").ok);
        ASSERT_TRUE(session.BindFeatureParameter(feature, "dz", "height").ok);
    }
    static FreeSize Free(const char* name, double value, double least, double most) { return {{}, name, value, least, most}; }

    std::string body;
};

TEST_F(GoalSeekTest, OneSizeReachesAMass) {
    GoalSearch search;
    search.sizes = {Free("height", 20, 5, 80)};
    search.goals = {{Measure::Mass, GoalKind::Reach, 100.0}};
    search.densityOf = [](const std::string&) { return 1000.0; };
    const auto found = FindSizes(session, search);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.AllMet());
    EXPECT_NEAR(found.value.sizes[0], 100000.0 / 2400.0, 0.01);
    EXPECT_LT(found.value.tries, 20);
    EXPECT_NEAR(Volume(body), 48000, 1e-6) << "the search leaves the document alone";
    ASSERT_TRUE(UseSizes(session, search.sizes, found.value.sizes).ok);
    EXPECT_NEAR(Volume(body), 100000, 20);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 48000, 1e-6);
}

TEST_F(GoalSeekTest, TheLeastAreaForAVolumeIsACube) {
    GoalSearch search;
    search.sizes = {Free("width", 60, 10, 100), Free("depth", 40, 10, 100), Free("height", 20, 10, 100)};
    search.goals = {{Measure::Area, GoalKind::Smallest}, {Measure::Volume, GoalKind::Reach, 64000}};
    const auto found = FindSizes(session, search);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.AllMet());
    EXPECT_NEAR(found.value.measured[0], 9600, 15) << found.value.tries;
}

TEST_F(GoalSeekTest, LimitsHold) {
    // The most volume with a width and depth of at most 100 together.
    ASSERT_TRUE(session.SetGlobalParameter("both", "width + depth").ok);
    GoalSearch search;
    search.sizes = {Free("width", 60, 10, 100), Free("depth", 20, 10, 100)};
    search.goals = {{Measure::Volume, GoalKind::Largest}, {Measure::Parameter, GoalKind::AtMost, 100, "both"}};
    const auto found = FindSizes(session, search);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.AllMet());
    EXPECT_NEAR(found.value.measured[0], 50000, 50) << found.value.tries;
}

TEST_F(GoalSeekTest, WhatCannotBeMetIsSaid) {
    GoalSearch search;
    search.sizes = {{session.ListFeatures().front().id, "dz", 20, 10, 30}};
    search.goals = {{Measure::SizeZ, GoalKind::AtLeast, 50}};
    const auto found = FindSizes(session, search);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_FALSE(found.value.AllMet());
    EXPECT_NEAR(found.value.sizes[0], 30, 0.01) << "as near as possible";
    EXPECT_FALSE(FindSizes(session, {}).ok);
    int seen = 0;
    EXPECT_FALSE(FindSizes(session, search, [&](int) { return ++seen < 1; }).ok) << "stopped at once";
}

} // namespace
} // namespace spark3d::tests
