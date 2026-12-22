// Normals and bends on the faces of a body.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/surface_samples.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace spark3d::kernel;

namespace {

SurfaceSamples Must(const Shape& shape) {
    auto samples = SampleSurface(shape);
    EXPECT_TRUE(samples.ok) << samples.error;
    EXPECT_EQ(samples.value.points.size(), samples.value.normals.size());
    EXPECT_EQ(samples.value.points.size(), samples.value.bends.size());
    return samples.value;
}

/// Every triangle looks the same way as the normals of its corners.
void ExpectNormalsOutwards(const SurfaceSamples& s) {
    for (const auto& t : s.triangles) {
        const auto& a = s.points[t[0]];
        const auto& b = s.points[t[1]];
        const auto& c = s.points[t[2]];
        const std::array<double, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const std::array<double, 3> v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const auto& n = s.normals[t[0]];
        const double along = n[0] * (u[1] * v[2] - u[2] * v[1]) + n[1] * (u[2] * v[0] - u[0] * v[2]) + n[2] * (u[0] * v[1] - u[1] * v[0]);
        ASSERT_GE(along, -1.0e-6);
    }
}

TEST(SurfaceSamplesTest, ABallBendsTheSameEverywhere) {
    const auto ball = Must(KernelAdapter::MakeSphere(10.0).value);
    EXPECT_GT(ball.triangles.size(), 5000U) << "fine enough to color";
    for (const auto& bend : ball.bends) { // Also at the poles
        ASSERT_NEAR(bend.most, 0.1, 1.0e-6);
        ASSERT_NEAR(bend.least, 0.1, 1.0e-6);
    }
    EXPECT_NEAR(ball.bends.front().Gaussian(), 0.01, 1.0e-7);
    EXPECT_NEAR(ball.bends.front().Mean(), 0.1, 1.0e-6);
    ExpectNormalsOutwards(ball);
}

TEST(SurfaceSamplesTest, AShaftBendsOutwardsAndABoreInwards) {
    const auto shaft = KernelAdapter::MakeCylinder(20.0, 30.0).value;
    const auto bore = KernelAdapter::MakeCylinder(5.0, 30.0).value;
    const auto tube = KernelAdapter::Boolean(shaft, bore, BooleanOp::Cut);
    ASSERT_TRUE(tube.ok) << tube.error;
    const auto samples = Must(tube.value);
    ExpectNormalsOutwards(samples);
    double low = 0.0;
    double high = 0.0;
    for (std::size_t i = 0; i < samples.bends.size(); ++i) {
        const auto& bend = samples.bends[i];
        low = std::min(low, bend.most);
        high = std::max(high, bend.most);
        ASSERT_NEAR(bend.Gaussian(), 0.0, 1.0e-9);
    }
    EXPECT_NEAR(high, 1.0 / 20.0, 1.0e-6);
    EXPECT_NEAR(low, -1.0 / 5.0, 1.0e-6);
}

TEST(SurfaceSamplesTest, ABoxIsFlat) {
    const auto box = Must(KernelAdapter::MakeBox(10, 20, 30).value);
    EXPECT_EQ(box.triangles.size(), 12U);
    for (const auto& bend : box.bends) {
        EXPECT_DOUBLE_EQ(bend.most, 0.0);
    }
    ExpectNormalsOutwards(box);
    EXPECT_FALSE(SampleSurface({}));
}

} // namespace
