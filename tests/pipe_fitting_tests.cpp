#include "spark3d/generators/routes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <tuple>
#include <vector>

// Tees, reducers, caps and short elbows of welded pipes, lines that drain, and hoses.

namespace {

using namespace spark3d;
using namespace spark3d::generators;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;
using Kind = PipePart::Kind;
using Lines = std::vector<FrameLine>;

constexpr double kPi = std::numbers::pi;

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    EXPECT_TRUE(volume) << volume.error;
    return volume.value;
}
double Ring(double outer, double wall) {
    return kPi * wall * (outer - wall);
}
int Count(const PipeRoute& route, Kind kind) {
    return static_cast<int>(std::ranges::count(route.parts, kind, &PipePart::kind));
}
void ExpectWhole(const PipeRoute& route) {
    for (std::size_t i = 0; i < route.parts.size(); ++i) {
        const auto report = KernelAdapter::Validate(route.parts[i].shape);
        EXPECT_TRUE(report.isValid) << i;
        EXPECT_EQ(report.solidCount, 1) << i;
        for (std::size_t k = 0; k < i; ++k) {
            const auto shared = KernelAdapter::Boolean(route.parts[i].shape, route.parts[k].shape, BooleanOp::Common);
            EXPECT_LT(shared && !shared.value.IsNull() ? VolumeOf(shared.value) : 0.0, 0.05) << i << " and " << k;
        }
    }
}
/// A pipe of the list for EN 10220 with tees.
PipeSpec Welded(int size, int branch) {
    const auto& main = PipeSizes(PipeStandard::En10220)[static_cast<std::size_t>(size)];
    const auto& side = PipeSizes(PipeStandard::En10220)[static_cast<std::size_t>(branch)];
    PipeSpec spec{main.outer, main.wall, main.elbow, true, {}};
    spec.branch = BranchSpec{side.outer, side.wall, side.elbow, {}, 0.0, FittingsOf(branch).reducer};
    spec.tee = {FittingsOf(size).tee, TeeOutlet(size, branch)};
    return spec;
}
const Lines kBranched{{{0, 0, 0}, {800, 0, 0}}, {{300, 0, 0}, {300, 400, 0}}};

TEST(PipeFittingTest, TablesFollowTheStandard) {
    ASSERT_EQ(PipeSizes(PipeStandard::En10220).size(), PipeSizes(PipeStandard::AsmeSch40).size());
    EXPECT_DOUBLE_EQ(FittingsOf(5).tee, 64.0); // DN 50
    EXPECT_DOUBLE_EQ(TeeOutlet(7, 5), 76.0);   // DN 80 with DN 50
    EXPECT_DOUBLE_EQ(TeeOutlet(11, 0), 0.0);
    for (int run = 0; run < 12; ++run) {
        double before = 0.0;
        for (int branch = 0; branch <= run; ++branch) {
            const double length = TeeOutlet(run, branch);
            EXPECT_TRUE(length == 0.0 || length >= before) << run << " " << branch;
            before = std::max(before, length);
        }
        EXPECT_DOUBLE_EQ(TeeOutlet(run, run), before) << run;
    }
}

TEST(PipeFittingTest, TeeReplacesPartOfThePipe) {
    const auto spec = Welded(7, 5);
    const auto route = MakePipe(kBranched, spec);
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    EXPECT_EQ(Count(route.value, Kind::Tee), 1);
    ASSERT_EQ(Count(route.value, Kind::Pipe), 3);
    EXPECT_NEAR(route.value.parts[0].length, 300.0 - 86.0, 1.0e-6);
    EXPECT_NEAR(route.value.parts[2].length, 500.0 - 86.0, 1.0e-6);
    EXPECT_NEAR(route.value.parts[3].length, 400.0 - 76.0, 1.0e-6);
    EXPECT_TRUE(route.value.parts[3].branch);
    EXPECT_NEAR(VolumeOf(route.value.parts[3].shape), 324.0 * Ring(60.3, 2.9), 1.0);
    const auto box = KernelAdapter::ComputeBoundingBox(route.value.parts[1].shape).value;
    EXPECT_NEAR(box.max.x - box.min.x, 172.0, 0.01);
    EXPECT_NEAR(box.max.y, 76.0, 0.01);
}

TEST(PipeFittingTest, FourWaysMakeACross) {
    auto spec = Welded(5, 5);
    const auto route = MakePipe({{{0, 0, 0}, {800, 0, 0}}, {{300, 0, 0}, {300, 300, 0}}, {{300, 0, 0}, {300, -300, 0}}}, spec);
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    EXPECT_EQ(Count(route.value, Kind::Cross), 1);
    EXPECT_EQ(Count(route.value, Kind::Pipe), 4);
}

TEST(PipeFittingTest, OtherBranchesStandOnThePipe) {
    // There is no tee for so small a branch, and none for a slanted one.
    for (const auto& [size, branch, end] : {std::tuple{11, 0, Vec3{300, 400, 0}}, std::tuple{7, 5, Vec3{600, 400, 0}}}) {
        const auto route = MakePipe({{{0, 0, 0}, {800, 0, 0}}, {{300, 0, 0}, end}}, Welded(size, branch));
        ASSERT_TRUE(route) << route.error;
        ExpectWhole(route.value);
        EXPECT_EQ(Count(route.value, Kind::Tee), 0);
        EXPECT_EQ(Count(route.value, Kind::Pipe), 2);
        EXPECT_LT(VolumeOf(route.value.parts[0].shape), 800.0 * Ring(size == 11 ? 219.1 : 88.9, size == 11 ? 6.3 : 3.2) - 100.0);
    }
    EXPECT_NE(MakePipe(kBranched, Welded(5, 7)).error.find("larger"), std::string::npos);
}

TEST(PipeFittingTest, TeesNeedRoom) {
    Lines close = kBranched;
    close.push_back({{400, 0, 0}, {400, -400, 0}});
    EXPECT_NE(MakePipe(close, Welded(7, 5)).error.find("too close"), std::string::npos);
    close[2] = {{600, 0, 0}, {600, -400, 0}};
    const auto route = MakePipe(close, Welded(7, 5));
    ASSERT_TRUE(route) << route.error;
    EXPECT_EQ(Count(route.value, Kind::Tee), 2);
    EXPECT_FALSE(MakePipe({{{0, 0, 0}, {800, 0, 0}}, {{50, 0, 0}, {50, 400, 0}}}, Welded(7, 5)));
}

TEST(PipeFittingTest, CapsAndReducersEndTheLine) {
    for (int size = 0; size < 12; ++size) {
        for (const auto standard : {PipeStandard::En10220, PipeStandard::AsmeSch40}) {
            const auto& pipe = PipeSizes(standard)[static_cast<std::size_t>(size)];
            PipeSpec spec{pipe.outer, pipe.wall, pipe.elbow, true, {}};
            spec.cap = FittingsOf(size).cap;
            const auto route = MakePipe({{{0, 0, 0}, {900, 0, 0}}}, spec);
            ASSERT_TRUE(route) << pipe.name << ": " << route.error;
            ExpectWhole(route.value);
            ASSERT_EQ(Count(route.value, Kind::Cap), 2) << pipe.name;
            const auto box = KernelAdapter::ComputeBoundingBox(route.value.parts[2].shape).value;
            EXPECT_NEAR(box.max.x, 900.0, 0.01);
            EXPECT_NEAR(box.min.x, 900.0 - spec.cap, 0.01);
            // The head is as thick as the pipe everywhere, so its volume is its middle surface times the wall.
            EXPECT_GT(VolumeOf(route.value.parts[2].shape), Ring(pipe.outer, pipe.wall) * (spec.cap - 0.26 * pipe.outer));
        }
    }
    auto spec = Welded(7, 5);
    spec.reducer = ReducerSize{33.7, 2.6, FittingsOf(7).reducer};
    const auto route = MakePipe(kBranched, spec);
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    ASSERT_EQ(Count(route.value, Kind::Reducer), 3);
    EXPECT_NEAR(route.value.parts[0].length, 300.0 - 86.0 - 89.0, 1.0e-6);
    const auto& last = route.value.parts.back();
    EXPECT_TRUE(last.branch);
    const auto box = KernelAdapter::ComputeBoundingBox(last.shape).value;
    EXPECT_NEAR(box.max.y - box.min.y, 76.0, 0.01);
    EXPECT_FALSE(MakePipe({{{0, 0, 0}, {100, 0, 0}}}, spec)) << "no room for two reducers";
}

TEST(SlopeTest, LevelPipesFallTowardTheEnd) {
    const Lines lines{{{0, 0, 500}, {1000, 0, 500}}, {{1000, 0, 500}, {1000, 0, 200}}, {{1000, 0, 200}, {1000, 2000, 200}}};
    const auto sloped = SlopeLines(lines, {2.0, {0, 0, 1}, false}, {});
    ASSERT_TRUE(sloped) << sloped.error;
    ASSERT_EQ(sloped.value.size(), 3U);
    EXPECT_NEAR(sloped.value[2].to.z, 200.0, 1.0e-9);
    EXPECT_NEAR(sloped.value[2].from.z, 240.0, 1.0e-9);
    EXPECT_NEAR(sloped.value[1].from.z, 540.0, 1.0e-9);
    EXPECT_NEAR(sloped.value[0].from.z, 560.0, 1.0e-9);
    // The other way round
    const auto back = SlopeLines(lines, {2.0, {0, 0, 1}, true}, {});
    ASSERT_TRUE(back);
    EXPECT_NEAR(back.value[0].from.z, 500.0, 1.0e-9);
    EXPECT_NEAR(back.value[2].to.z, 200.0 + 60.0, 1.0e-9);
    EXPECT_TRUE(MakePipe(sloped.value, {60.3, 2.9, 76.0, true, {}}));
}

TEST(SlopeTest, FixedEndsNeedAnUprightPart) {
    const Lines lines{{{0, 0, 500}, {1000, 0, 500}}, {{1000, 0, 500}, {1000, 0, 200}}, {{1000, 0, 200}, {1000, 2000, 200}}};
    const auto sloped = SlopeLines(lines, {2.0, {0, 0, 1}, false}, {{0, 0, 500}, {1000, 2000, 200}});
    ASSERT_TRUE(sloped) << sloped.error;
    EXPECT_NEAR(sloped.value[0].from.z, 500.0, 1.0e-9);
    EXPECT_NEAR(sloped.value[0].to.z, 480.0, 1.0e-9);
    EXPECT_NEAR(sloped.value[2].from.z, 240.0, 1.0e-9);
    EXPECT_NEAR(sloped.value[2].to.z, 200.0, 1.0e-9);
    EXPECT_NE(SlopeLines(lines, {15.0, {0, 0, 1}, false}, {{0, 0, 500}, {1000, 2000, 200}}).error.find("height"), std::string::npos);
    const Lines level{{{0, 0, 0}, {1000, 0, 0}}, {{1000, 0, 0}, {1000, 500, 0}}};
    EXPECT_NE(SlopeLines(level, {1.0, {0, 0, 1}, false}, {{0, 0, 0}, {1000, 500, 0}}).error.find("upright"), std::string::npos);
}

TEST(SlopeTest, BranchesDrainIntoTheMainPipe) {
    const auto sloped = SlopeLines(kBranched, {1.0, {0, 0, 1}, false}, {});
    ASSERT_TRUE(sloped) << sloped.error;
    for (const auto& line : sloped.value) {
        if (line.to.y > 1.0) {
            EXPECT_NEAR(line.from.z, 5.0, 1.0e-9);
            EXPECT_NEAR(line.to.z, 9.0, 1.0e-9);
        }
    }
    const auto route = MakePipe(sloped.value, Welded(7, 5));
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    EXPECT_EQ(Count(route.value, Kind::Tee), 1);
    const Lines loop{{{0, 0, 0}, {100, 0, 0}}, {{100, 0, 0}, {100, 100, 0}}, {{100, 100, 0}, {0, 0, 0}}};
    EXPECT_NE(SlopeLines(loop, {}, {}).error.find("loop"), std::string::npos);
}

const RoutePort kLeft{{0, 0, 0}, {1, 0, 0}};
const RoutePort kUp{{500, 300, 200}, {0, 0, 1}};

TEST(HoseTest, RunsSmoothlyBetweenTwoPlaces) {
    HoseSpec spec;
    spec.sleeves = true;
    const auto facts = DescribeHose({kLeft, kUp}, {}, spec);
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_GE(facts.value.tightest, 100.0);
    EXPECT_GT(facts.value.length, 616.0); // The straight way
    const auto route = MakeHose({kLeft, kUp}, {}, spec);
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    ASSERT_EQ(route.value.parts.size(), 3U);
    EXPECT_EQ(Count(route.value, Kind::Sleeve), 2);
    const double volume = facts.value.length * Ring(20.0, 3.0);
    EXPECT_NEAR(VolumeOf(route.value.parts[0].shape), volume, 0.002 * volume);
}

TEST(HoseTest, HangsWhenItIsLongerThanItNeedsToBe) {
    const RoutePort right{{500, 0, 0}, {-1, 0, 0}};
    HoseSpec spec;
    spec.minRadius = 60.0;
    const auto direct = DescribeHose({kLeft, right}, {}, spec);
    ASSERT_TRUE(direct) << direct.error;
    EXPECT_NEAR(direct.value.length, 500.0, 1.0e-3);
    spec.length = 560.0;
    const auto route = MakeHose({kLeft, right}, {}, spec);
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    EXPECT_NEAR(route.value.parts[0].length, 560.0, 0.05);
    const auto box = KernelAdapter::ComputeBoundingBox(route.value.parts[0].shape).value;
    EXPECT_LT(box.min.z, -50.0);
    EXPECT_NEAR(box.max.y, 10.0, 0.5);
    spec.length = 480.0;
    EXPECT_NE(MakeHose({kLeft, right}, {}, spec).error.find("at least 500 mm"), std::string::npos);
}

TEST(HoseTest, FollowsDrawnCorners) {
    HoseSpec spec;
    const Lines way{{{0, 0, 0}, {400, 0, 0}}, {{400, 0, 0}, {600, 300, 0}}, {{600, 300, 0}, {1000, 300, 0}}};
    const auto route = MakeHose({}, way, spec);
    ASSERT_TRUE(route) << route.error;
    ExpectWhole(route.value);
    const auto box = KernelAdapter::ComputeBoundingBox(route.value.parts[0].shape).value;
    EXPECT_NEAR(box.min.x, 0.0, 0.01);
    EXPECT_NEAR(box.max.x, 1000.0, 0.01);
    EXPECT_GT(route.value.parts[0].length, 1100.0);
    // Backward lines and places give the same hose.
    const Lines reversed{way[2], way[1], way[0]};
    const auto same = DescribeHose({{{0, 0, 0}, {1, 0, 0}}, {{1000, 300, 0}, {-1, 0, 0}}}, reversed, spec);
    ASSERT_TRUE(same) << same.error;
    EXPECT_NEAR(same.value.length, route.value.parts[0].length, 1.0e-6);
}

TEST(HoseTest, SaysWhatDoesNotWork) {
    HoseSpec spec;
    spec.minRadius = 300.0;
    EXPECT_NE(MakeHose({kLeft, {{0, 100, 0}, {1, 0, 0}}}, {}, spec).error.find("at least 300 mm"), std::string::npos);
    EXPECT_FALSE(MakeHose({kLeft}, {}, {}));
    EXPECT_FALSE(MakeHose({kLeft, kLeft}, {}, {}));
    EXPECT_NE(MakeHose({}, kBranched, {}).error.find("without branches"), std::string::npos);
    spec = {};
    spec.wall = 10.0;
    EXPECT_FALSE(MakeHose({kLeft, kUp}, {}, spec));
}

} // namespace
