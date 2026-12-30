#include "spark3d/kernel/flat_outline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::kernel;
constexpr double kPi = std::numbers::pi;

/// A plate of 80 x 50 x 4 mm that lies askew in space, with a hole of 10 mm and one corner cut off round
Shape Plate(double tilt) {
    const Vec3 u{std::cos(tilt), 0.0, std::sin(tilt)};
    const Plane3 plane{{5.0, 6.0, 7.0}, {-u.z, 0.0, u.x}, u};
    const std::vector<ProfileCurve> curves{{SketchCurveKind::Line, {{0.0, 0.0}, {80.0, 0.0}}},
                                           {SketchCurveKind::Line, {{80.0, 0.0}, {80.0, 30.0}}},
                                           {SketchCurveKind::Arc, {{60.0, 30.0}, {80.0, 30.0}, {60.0, 50.0}}},
                                           {SketchCurveKind::Line, {{60.0, 50.0}, {0.0, 50.0}}},
                                           {SketchCurveKind::Line, {{0.0, 50.0}, {0.0, 0.0}}},
                                           {SketchCurveKind::Circle, {{20.0, 25.0}}, 5.0}};
    const auto faces = MakeProfileFaces(curves, plane);
    EXPECT_TRUE(faces) << faces.error;
    return ExtrudeFaces(faces.value, {4.0 * plane.normal.x, 0.0, 4.0 * plane.normal.z}).value;
}

double LengthOf(const PathLoop& loop) {
    double sum = 0.0;
    for (const auto& piece : loop) {
        sum += piece.Length();
    }
    return sum;
}

double AreaOf(const PathLoop& loop) {
    double sum = 0.0;
    for (const auto& piece : loop) {
        for (int i = 0; i < 1000; ++i) {
            const auto a = piece.At(i / 1000.0);
            const auto b = piece.At((i + 1) / 1000.0);
            sum += (a.u * b.v - b.u * a.v) / 2.0;
        }
    }
    return sum;
}

TEST(FlatOutline, FindsTheOutlineOfAPlateAnywhere) {
    for (const double tilt : {0.0, 0.7, 2.5}) {
        const auto outline = FindFlatOutline(Plate(tilt));
        ASSERT_TRUE(outline) << outline.error;
        EXPECT_NEAR(outline.value.thickness, 4.0, 1e-9);
        EXPECT_TRUE(outline.value.isExact);
        EXPECT_EQ(outline.value.border.size(), 5U);
        ASSERT_EQ(outline.value.holes.size(), 1U);
        EXPECT_NEAR(LengthOf(outline.value.border), 80 + 30 + 60 + 50 + 10 * kPi, 1e-6);
        EXPECT_NEAR(AreaOf(outline.value.border), 4000 - 400 + 100 * kPi, 0.01);
        EXPECT_NEAR(AreaOf(outline.value.holes[0]), -25 * kPi, 0.01);
        EXPECT_NEAR(outline.value.area, 3600 + 75 * kPi, 1e-6);
    }
}

TEST(FlatOutline, SaysWhenABodyIsMoreThanFlat) {
    const auto box = KernelAdapter::MakeBox(60, 40, 5).value;
    const auto pocket = KernelAdapter::Boolean(box, KernelAdapter::MakeBox(10, 10, 3, {5, 5, 3}).value, BooleanOp::Cut);
    ASSERT_TRUE(pocket);
    const auto outline = FindFlatOutline(pocket.value);
    ASSERT_TRUE(outline) << outline.error;
    EXPECT_FALSE(outline.value.isExact);
    EXPECT_TRUE(outline.value.holes.empty()); // The side without the pocket is larger
    EXPECT_FALSE(FindFlatOutline({}));
    EXPECT_FALSE(FindFlatOutline(KernelAdapter::MakeSphere(5.0).value));
}

TEST(FlatOutline, TurnsOtherCurvesIntoArcs) {
    const auto outline = OutlineOf({{SketchCurveKind::Ellipse, {{0.0, 0.0}, {30.0, 0.0}}, 12.0}}, 0.01);
    ASSERT_TRUE(outline) << outline.error;
    EXPECT_NEAR(AreaOf(outline.value.border), 360 * kPi, 1.0);
    EXPECT_LT(outline.value.border.size(), 80U);
    for (const auto& piece : outline.value.border) {
        for (const double part : {0.1, 0.5, 0.8}) {
            const auto p = piece.At(part);
            EXPECT_NEAR(std::hypot(p.u / 30.0, p.v / 12.0), 1.0, 0.002);
        }
    }
}

TEST(FlatOutline, MovesLoopsOutAndIn) {
    const auto outline = FindFlatOutline(Plate(0.0)).value;
    const auto out = OffsetLoop(outline.border, 2.0);
    ASSERT_TRUE(out) << out.error;
    ASSERT_EQ(out.value.size(), 1U);
    EXPECT_NEAR(LengthOf(out.value[0]), LengthOf(outline.border) + 4 * kPi, 1e-6);
    const auto hole = OffsetLoop(outline.holes[0], -2.0);
    ASSERT_TRUE(hole) << hole.error;
    ASSERT_EQ(hole.value.size(), 1U);
    EXPECT_NEAR(AreaOf(hole.value[0]), -9 * kPi, 0.01);
    const auto none = OffsetLoop(outline.holes[0], -6.0);
    EXPECT_TRUE(!none || none.value.empty());
    EXPECT_FALSE(OffsetLoop({}, 1.0));
}

TEST(FlatOutline, ANarrowNeckGivesTwoLoops) {
    // Two squares of 20 mm with a bridge of 4 mm between them
    const std::vector<Vec2> corners{{0, 0}, {20, 0}, {20, 8}, {30, 8}, {30, 0}, {50, 0}, {50, 20}, {30, 20}, {30, 12}, {20, 12}, {20, 20}, {0, 20}};
    PathLoop loop;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        loop.push_back({corners[i], corners[(i + 1) % corners.size()], {}, 0.0});
    }
    const auto inside = OffsetLoop(loop, -3.0);
    ASSERT_TRUE(inside) << inside.error;
    EXPECT_EQ(inside.value.size(), 2U);
}

} // namespace
