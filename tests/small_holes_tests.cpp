// Holes that calculations leave out
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/envelope.hpp"
#include "spark3d/kernel/small_holes.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::kernel;

Shape Drill(const Shape& body, double radius, double height, Vec3 at, BooleanOp op = BooleanOp::Cut) {
    Axis3 axis;
    axis.origin = at;
    const auto tool = KernelAdapter::MakeCylinder(radius, height, axis);
    EXPECT_TRUE(tool) << tool.error;
    const auto out = KernelAdapter::Boolean(body, tool.value, op);
    EXPECT_TRUE(out) << out.error;
    return out.value;
}

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

TEST(SmallHolesTest, OnlySmallHolesAreFilled) {
    Shape plate = KernelAdapter::MakeBox(40.0, 20.0, 1.6).value;
    plate = Drill(plate, 0.5, 5.0, {5, 5, -1});       // Through
    plate = Drill(plate, 0.5, 5.0, {8, 5, 1.0});      // With a bottom
    plate = Drill(plate, 1.6, 5.0, {30, 10, -1});     // Large
    plate = Drill(plate, 0.5, 3.0, {15, 10, 1.0}, BooleanOp::Fuse); // A pin
    const auto filled = FillSmallHoles(plate, 1.0);
    ASSERT_TRUE(filled) << filled.error;
    EXPECT_EQ(filled.value.holes, 2);
    const double pi = std::numbers::pi;
    EXPECT_NEAR(Volume(filled.value.shape), Volume(plate) + pi * 0.25 * (1.6 + 0.6), 1.0e-6);

    const auto before = KernelAdapter::EnumerateFaces(plate);
    const auto after = KernelAdapter::EnumerateFaces(filled.value.shape);
    ASSERT_EQ(filled.value.faceIndices.size(), before.size());
    EXPECT_EQ(std::ranges::count(filled.value.faceIndices, -1), 3);
    for (const auto& face : before) {
        const int now = filled.value.faceIndices[static_cast<std::size_t>(face.index)];
        if (now >= 0) {
            ASSERT_LT(static_cast<std::size_t>(now), after.size());
            EXPECT_EQ(after[static_cast<std::size_t>(now)].surfaceType, face.surfaceType);
            EXPECT_GT(std::abs(after[static_cast<std::size_t>(now)].area), std::abs(face.area) - 1.0e-9);
        }
    }
}

TEST(SmallHolesTest, HoleThroughAnEdgeStays) {
    Shape plate = KernelAdapter::MakeBox(40.0, 20.0, 1.6).value;
    plate = Drill(plate, 0.5, 5.0, {0, 5, -1});
    const auto filled = FillSmallHoles(plate, 3.0);
    ASSERT_TRUE(filled) << filled.error;
    EXPECT_EQ(filled.value.holes, 0);
    EXPECT_NEAR(Volume(filled.value.shape), Volume(plate), 1.0e-9);
}

TEST(SmallHolesTest, HolesThatMeetAreFilledTogetherOrStay) {
    Shape block = KernelAdapter::MakeBox(20.0, 20.0, 10.0).value;
    block = Drill(block, 1.0, 12.0, {10, 10, -1});
    Axis3 across;
    across.origin = {-1, 10, 5};
    across.direction = {1, 0, 0};
    const auto tool = KernelAdapter::MakeCylinder(0.5, 12.0, across);
    ASSERT_TRUE(tool) << tool.error;
    block = KernelAdapter::Boolean(block, tool.value, BooleanOp::Cut).value;
    const auto filled = FillSmallHoles(block, 1.0); // Only the one that ends in the larger one
    ASSERT_TRUE(filled) << filled.error;
    EXPECT_EQ(filled.value.holes, 1);
    EXPECT_GT(Volume(filled.value.shape), Volume(block));
    EXPECT_FALSE(FillSmallHoles({}, 1.0));
}

TEST(EnvelopeTest, FindsWhatCanBeSeenFromOutside) {
    const auto box = [](double size, double at) {
        const auto made = KernelAdapter::MakeBox(size, size, size, {at, at, at});
        EXPECT_TRUE(made) << made.error;
        return made.value;
    };
    // A hollow box, with a cube inside and a tiny one on its corner
    const auto hollow = KernelAdapter::Boolean(box(100, 0), box(80, 10), spark3d::kernel::BooleanOp::Cut);
    ASSERT_TRUE(hollow) << hollow.error;
    const auto seen = spark3d::kernel::SeenFromOutside({hollow.value, box(20, 40), box(0.05, 100)});
    ASSERT_TRUE(seen) << seen.error;
    EXPECT_EQ(seen.value, (std::vector<bool>{true, false, true}));

    const auto full = spark3d::kernel::FillVoids(hollow.value);
    ASSERT_TRUE(full) << full.error;
    EXPECT_EQ(full.value.voids, 1);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(full.value.shape).value, 1.0e6, 1.0);
}

TEST(EnvelopeTest, JoinsWhatTouches) {
    const auto left = KernelAdapter::MakeBox(10, 10, 10, {0, 0, 0});
    const auto right = KernelAdapter::MakeBox(10, 10, 10, {10, 0, 0});
    const auto apart = KernelAdapter::MakeBox(10, 10, 10, {50, 0, 0});
    const auto joined = spark3d::kernel::JoinShapes({left.value, right.value, apart.value});
    ASSERT_TRUE(joined) << joined.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(joined.value).value, 3000.0, 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(joined.value).size(), 12U); // Two blocks
}

} // namespace
