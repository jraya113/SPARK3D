// Comparing two bodies, and cross sections.
#include "spark3d/kernel/compare.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::kernel;

Shape Box(double dx, double dy, double dz, const Vec3& at = {}) {
    return KernelAdapter::MakeBox(dx, dy, dz, at).value;
}

Result<Shape> Join(BooleanOp op, const Shape& a, const Shape& b) {
    return KernelAdapter::Boolean(a, b, op);
}

TEST(CompareTest, EqualBodiesMatchCompletely) {
    const auto result = CompareShapes(Box(10, 20, 30), Box(10, 20, 30));
    ASSERT_TRUE(result) << result.error;
    EXPECT_TRUE(result.value.missing.empty());
    EXPECT_TRUE(result.value.extra.empty());
    EXPECT_NEAR(result.value.Match(), 1.0, 1.0e-9);
}

TEST(CompareTest, SeesASmallChangeOfALikeBody) {
    // As many faces, edges and corners, and the same volume.
    const auto result = CompareShapes(Box(10, 20, 30), Box(20, 10, 30));
    ASSERT_TRUE(result) << result.error;
    EXPECT_EQ(result.value.missing.size(), 1U);
    EXPECT_EQ(result.value.extra.size(), 1U);
    const auto moved = CompareShapes(Box(10, 20, 30), Box(10, 20, 30, {0.01, 0, 0}));
    ASSERT_TRUE(moved) << moved.error;
    EXPECT_FALSE(moved.value.missing.empty());
}

TEST(CompareTest, FindsWhereMaterialIsMissingOrTooMuch) {
    // The rebuilt block is 1 mm too long and lacks the two feet, of which one is larger.
    const auto feet = Join(BooleanOp::Fuse, Box(2, 20, 5, {0, 0, -5}), Box(3, 20, 5, {7, 0, -5}));
    ASSERT_TRUE(feet) << feet.error;
    const auto original = Join(BooleanOp::Fuse, Box(10, 20, 30), feet.value);
    ASSERT_TRUE(original) << original.error;
    const auto result = CompareShapes(original.value, Box(11, 20, 30));
    ASSERT_TRUE(result) << result.error;
    ASSERT_EQ(result.value.missing.size(), 2u);
    EXPECT_NEAR(result.value.missing[0].volume, 300.0, 1.0e-6) << "the largest comes first";
    EXPECT_NEAR(result.value.missing[0].bounds.min.x, 7.0, 1.0e-3);
    EXPECT_NEAR(result.value.missing[1].volume, 200.0, 1.0e-6);
    ASSERT_EQ(result.value.extra.size(), 1u);
    EXPECT_NEAR(result.value.extra[0].volume, 600.0, 1.0e-6);
    EXPECT_NEAR(result.value.Match(), 6000.0 / 7100.0, 1.0e-9);
}

TEST(CompareTest, BodiesApartHaveNothingInCommon) {
    const auto result = CompareShapes(Box(10, 10, 10), Box(10, 10, 10, {50, 0, 0}));
    ASSERT_TRUE(result) << result.error;
    EXPECT_NEAR(result.value.Match(), 0.0, 1.0e-9);
    EXPECT_FALSE(CompareShapes(Box(10, 10, 10), {}));
}

/// A wheel with a wavy rim, drilled in the middle.
Shape Wheel(double bore, const Vec3& at) {
    Shape wheel = KernelAdapter::MakeCylinder(20, 8, {at, {0, 0, 1}}).value;
    for (int i = 0; i < 12; ++i) {
        const double turn = i * std::numbers::pi / 6.0;
        const Vec3 place{at.x + 20 * std::cos(turn), at.y + 20 * std::sin(turn), at.z};
        wheel = Join(BooleanOp::Cut, wheel, KernelAdapter::MakeCylinder(3, 8, {place, {0, 0, 1}}).value).value;
    }
    return Join(BooleanOp::Cut, wheel, KernelAdapter::MakeCylinder(bore, 8, {at, {0, 0, 1}}).value).value;
}

TEST(CompareTest, FacesThatAlmostTouchAreTheSame) {
    // As far apart as two models of one part after they went through a file.
    const auto equal = CompareShapes(Wheel(5, {}), Wheel(5, {0.00004, 0.00003, 0}));
    ASSERT_TRUE(equal) << equal.error;
    EXPECT_TRUE(equal.value.missing.empty());
    EXPECT_TRUE(equal.value.extra.empty());

    const auto wider = CompareShapes(Wheel(5, {}), Wheel(6, {0.00004, 0.00003, 0}));
    ASSERT_TRUE(wider) << wider.error;
    ASSERT_EQ(wider.value.missing.size(), 1U);
    EXPECT_NEAR(wider.value.missing.front().volume, std::numbers::pi * 11 * 8, 0.01);
    EXPECT_TRUE(wider.value.extra.empty());
}

TEST(CompareTest, ACrossSectionShowsTheWalls) {
    const auto tube = Join(BooleanOp::Cut, KernelAdapter::MakeCylinder(10, 40).value, KernelAdapter::MakeCylinder(8, 40).value);
    ASSERT_TRUE(tube) << tube.error;
    const auto cut = CrossSection(tube.value, {{0, 0, 15}, {0, 0, 1}, {1, 0, 0}});
    ASSERT_TRUE(cut) << cut.error;
    const auto edges = KernelAdapter::EnumerateEdges(cut.value);
    EXPECT_TRUE(std::any_of(edges.begin(), edges.end(), [](const auto& e) { return std::abs(e.radius - 8.0) < 1.0e-6; }));
    EXPECT_TRUE(std::any_of(edges.begin(), edges.end(), [](const auto& e) { return std::abs(e.radius - 10.0) < 1.0e-6; }));
    double area = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(cut.value)) {
        area += face.area;
        EXPECT_NEAR(face.centroid.z, 15.0, 1.0e-6);
    }
    EXPECT_NEAR(area, std::numbers::pi * 36.0, 1.0e-6);
    EXPECT_FALSE(CrossSection(tube.value, {{0, 0, 100}, {0, 0, 1}, {1, 0, 0}}));
}

} // namespace
