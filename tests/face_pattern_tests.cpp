// Small shapes that are spread over a face and change in size.
#include "spark3d/kernel/face_pattern.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::kernel;

int FaceLooking(const Shape& body, double x, double y, double z) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == FaceSurfaceType::Plane && face.normal.x * x + face.normal.y * y + face.normal.z * z > 0.99) {
            return face.index;
        }
    }
    return -1;
}
int RoundFace(const Shape& body) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType != FaceSurfaceType::Plane) {
            return face.index;
        }
    }
    return -1;
}
double VolumeOf(const Shape& body) {
    return KernelAdapter::ComputeVolume(body).value;
}

TEST(FacePatternTest, HolesGrowAcrossAPlate) {
    const auto plate = KernelAdapter::MakeBox(100.0, 60.0, 4.0).value;
    const int top = FaceLooking(plate, 0, 0, 1);
    FacePattern s;
    s.height = 0.0; // Through
    const auto spots = PlanFacePattern(plate, top, s);
    ASSERT_TRUE(spots) << spots.error;
    EXPECT_GT(spots.value.size(), 180u);
    const auto [smaller, large] = std::minmax_element(spots.value.begin(), spots.value.end(), [](const auto& a, const auto& b) { return a.size < b.size; });
    EXPECT_NEAR(smaller->size, 2.0, 0.15);
    EXPECT_NEAR(large->size, 4.0, 0.15);
    EXPECT_GT(std::hypot(smaller->at.x - large->at.x, smaller->at.y - large->at.y), 55.0);
    double removed = 0.0;
    for (const auto& spot : spots.value) {
        removed += std::numbers::pi / 4.0 * spot.size * spot.size * 4.0;
        EXPECT_GE(std::min({spot.at.x, 100.0 - spot.at.x, spot.at.y, 60.0 - spot.at.y}), 1.0 + 0.5 * spot.size - 1.0e-6);
    }
    const auto made = MakeFacePattern(plate, top, s);
    ASSERT_TRUE(made) << made.error;
    EXPECT_NEAR(VolumeOf(made.value), 24000.0 - removed, 0.1);
}

TEST(FacePatternTest, EveryObjectAndLayoutWorksRaisedAndCut) {
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, 6.0).value;
    const int top = FaceLooking(plate, 0, 0, 1);
    for (const auto object : {PatternObject::Dome, PatternObject::Cylinder, PatternObject::Box, PatternObject::Hexagon, PatternObject::Cone}) {
        for (const auto layout : {PatternLayout::Rectangular, PatternLayout::Triangular, PatternLayout::Honeycomb, PatternLayout::Rings, PatternLayout::Spokes}) {
            SCOPED_TRACE(static_cast<int>(object) * 10 + static_cast<int>(layout));
            FacePattern s;
            s.object = object;
            s.layout = layout;
            s.growth = PatternGrowth::Outward;
            s.spacing = 6.0;
            s.spokes = 6;
            s.startSize = 2.0;
            s.endSize = 4.0;
            const auto spots = PlanFacePattern(plate, top, s);
            ASSERT_TRUE(spots) << spots.error;
            ASSERT_GT(spots.value.size(), 8u);
            double sum = 0.0; // Of one mm high objects
            for (const auto& spot : spots.value) {
                const double r = 0.5 * spot.size, square = spot.size * spot.size;
                sum += object == PatternObject::Dome       ? std::numbers::pi / 6.0 * (3.0 * r * r + 1.0)
                       : object == PatternObject::Cylinder ? std::numbers::pi * r * r
                       : object == PatternObject::Box      ? square
                       : object == PatternObject::Hexagon  ? square * 0.5 * std::sqrt(3.0)
                                                           : std::numbers::pi * r * r * (1.0 + 0.4 + 0.16) / 3.0;
            }
            const auto cut = MakeFacePattern(plate, top, s);
            ASSERT_TRUE(cut) << cut.error;
            EXPECT_NEAR(9600.0 - VolumeOf(cut.value), sum, 0.01 * sum);
            s.result = PatternResult::Raise;
            const auto raised = MakeFacePattern(plate, top, s);
            ASSERT_TRUE(raised) << raised.error;
            EXPECT_NEAR(VolumeOf(raised.value) - 9600.0, sum, 0.01 * sum);
        }
    }
}

TEST(FacePatternTest, GoesAroundACylinderWithoutASeam) {
    const auto rod = KernelAdapter::MakeCylinder(10.0, 40.0).value;
    FacePattern s;
    s.layout = PatternLayout::Rectangular;
    s.spacing = 5.0;
    s.startSize = s.endSize = 2.5;
    const auto spots = PlanFacePattern(rod, RoundFace(rod), s);
    ASSERT_TRUE(spots) << spots.error;
    EXPECT_EQ(spots.value.size() % 13, 0u); // 62.8 / 5
    for (const auto& spot : spots.value) {
        EXPECT_NEAR(std::hypot(spot.at.x, spot.at.y), 10.0, 1.0e-6);
        EXPECT_NEAR(spot.out.x * spot.at.x + spot.out.y * spot.at.y, 10.0, 1.0e-6);
    }
    const auto made = MakeFacePattern(rod, RoundFace(rod), s);
    ASSERT_TRUE(made) << made.error;
    EXPECT_LT(VolumeOf(made.value), VolumeOf(rod) - 0.8 * static_cast<double>(spots.value.size()) * 4.9);
}

TEST(FacePatternTest, FollowsABall) {
    const auto ball = KernelAdapter::MakeSphere(20.0).value;
    FacePattern s;
    s.object = PatternObject::Dome;
    s.result = PatternResult::Raise;
    s.startSize = 2.0;
    s.endSize = 5.0;
    s.spacing = 7.0;
    s.growth = PatternGrowth::Upward;
    const auto made = MakeFacePattern(ball, 0, s);
    ASSERT_TRUE(made) << made.error;
    EXPECT_GT(VolumeOf(made.value), VolumeOf(ball) + 100.0);
}

TEST(FacePatternTest, RefusesWhatCannotWork) {
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, 6.0).value;
    const int top = FaceLooking(plate, 0, 0, 1);
    FacePattern s;
    s.endSize = 8.0;
    EXPECT_NE(PlanFacePattern(plate, top, s).error.find("overlap"), std::string::npos);
    s.startSize = s.endSize = 0.05;
    s.spacing = 0.1;
    EXPECT_NE(PlanFacePattern(plate, top, s).error.find("larger spacing"), std::string::npos);
    s.spacing = 5.0;
    s.margin = 30.0;
    EXPECT_FALSE(PlanFacePattern(plate, top, s));
    s.margin = 1.0;
    s.startSize = 0.0;
    EXPECT_FALSE(PlanFacePattern(plate, top, s));
}

TEST(FacePatternTest, SpacingsBeyondCountingAreRefused) {
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, 6.0).value;
    const int top = FaceLooking(plate, 0, 0, 1);
    for (const auto layout : {PatternLayout::Rectangular, PatternLayout::Triangular, PatternLayout::Honeycomb, PatternLayout::Rings}) {
        SCOPED_TRACE(static_cast<int>(layout));
        for (const double spacing : {1.0e-5, 1.0e-12, 1.0e-300}) {
            FacePattern s;
            s.layout = layout;
            s.spacing = spacing;
            s.rowSpacing = 5.0;
            EXPECT_NE(PlanFacePattern(plate, top, s).error.find("larger spacing"), std::string::npos) << spacing;
        }
    }
}

} // namespace
