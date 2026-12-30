// Watching a finished program: where the tool is, and how the block looks at any time
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/machining/job.hpp"
#include "spark3d/machining/replay.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {

using namespace spark3d;
using namespace spark3d::machining;

ProgramFile FileOf(const char* text) { return {"test", text, {1}}; }

constexpr char kSquare[] = "G21 G90\nM3 S1000\nG0 X0 Y0\nG1 Z-2 F600\nG1 X20\nG1 Y10\nG2 X20 Y-10 I0 J-10\nG0 Z5\nM5\nM2\n";

TEST(MachiningReplay, FollowsTheTime) {
    const ProgramTimes times({FileOf(kSquare)}, UsualMachine(MachineKind::Mill, Controller::Grbl));
    const double corner = times.TimeOf(0, 5);
    const auto at = times.At(corner);
    EXPECT_NEAR(at.tip.x, 20.0, 1e-9);
    EXPECT_EQ(at.line, 5);
    EXPECT_EQ(at.tool, 1);
    EXPECT_NEAR(times.At(corner - 1.0).tip.x, 10.0, 1e-6) << "600 mm/min are 10 mm in a second";
    EXPECT_NEAR(times.At(1.0e9).tip.z, 5.0, 1e-9);
    const auto cuts = times.Cuts(corner - 1.0, corner + 0.5);
    ASSERT_EQ(cuts.size(), 1U);
    EXPECT_NEAR(cuts[0].front().x, 10.0, 1e-6);
    EXPECT_NEAR(cuts[0].back().y, 5.0, 1e-6);
    EXPECT_EQ(times.Cuts(0.0, times.Seconds()).size(), 1U);
}

TEST(MachiningReplay, NothingToWatch) {
    const ProgramTimes times({FileOf("")}, UsualMachine(MachineKind::Mill, Controller::Grbl));
    EXPECT_EQ(times.Seconds(), 0.0);
    EXPECT_EQ(times.At(3.0).line, 0);
    EXPECT_TRUE(times.Cuts(0.0, 1.0).empty());
}

/// Going to a time at once and going there step by step show the same block, and the end is that of the check.
TEST(MachiningReplay, TheBlockIsTheSameFromAnywhere) {
    const auto block = kernel::KernelAdapter::MakeBox(30, 20, 8, {}).value;
    MachiningPlan plan;
    plan.mill = {StarterSetup("body")};
    plan.mill[0].operations.resize(1);
    const auto result = RunMill(plan, 0, [&](const std::string&) { return kernel::MeshFromShape(block, 0.01).value; });
    ASSERT_EQ(result.problem, "");
    const ProgramTimes times(result.files, plan.mill[0].machine);
    const BlockReplay replay(times, result.files, result.before, plan.mill[0].tools);
    double last = replay.At(0.0).Volume();
    EXPECT_NEAR(last, 34.0 * 24.0 * 9.0, 1.0);
    for (int step = 1; step <= 20; ++step) {
        const double now = replay.At(times.Seconds() * step / 20.0).Volume();
        EXPECT_LE(now, last + 1e-3);
        last = now;
    }
    EXPECT_NEAR(last, result.review.stock.Volume(), 0.01 * last);
    EXPECT_NEAR(replay.At(0.0).Volume(), 34.0 * 24.0 * 9.0, 1.0) << "back again";
}

TEST(MachiningReplay, ShadesFlatSidesFlat) {
    const kernel::BoundingBox box{{0, 0, 0}, {10, 10, 5}};
    const auto shaded = Shaded(MeshOf(FullBlock(box, GridOver(box, 1.0)), 0.5));
    ASSERT_FALSE(shaded.points.empty());
    ASSERT_EQ(shaded.points.size(), shaded.normals.size());
    for (const auto& n : shaded.normals) {
        EXPECT_NEAR(std::max({std::abs(n[0]), std::abs(n[1]), std::abs(n[2])}), 1.0F, 1e-4F);
    }
}

} // namespace
