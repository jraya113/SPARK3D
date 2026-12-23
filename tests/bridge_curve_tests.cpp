// Curves that join two lines smoothly.
#include "spark3d/kernel/bridge_curve.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/space_curves.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <optional>

using namespace spark3d::kernel;

namespace {

Shape Line(const Vec3& from, const Vec3& to) {
    const auto lines = MakeSpaceCurves({{{from, to}}}, {});
    EXPECT_TRUE(lines.ok) << lines.error;
    return AsPath(lines.value).value;
}
Vec3 At(const Shape& line, double part) {
    const auto place = PointOnLine(line, part);
    EXPECT_TRUE(place.ok) << place.error;
    return place.value;
}
double Distance(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}
/// The bend of a line close to one of its ends, from three points.
double BendNear(const Shape& line, bool atEnd) {
    const auto at = [&](double part) { return At(line, atEnd ? 1.0 - part : part); };
    const Vec3 p = at(0.0);
    const Vec3 q = at(0.002);
    const Vec3 r = at(0.004);
    const double a = Distance(p, q);
    const double b = Distance(q, r);
    const double c = Distance(p, r);
    const double s = (a + b + c) / 2;
    return 4.0 * std::sqrt(std::max(0.0, s * (s - a) * (s - b) * (s - c))) / (a * b * c);
}

} // namespace

TEST(BridgeCurveTest, JoinsTheEndsOfTwoLines) {
    const Shape low = Line({0, 0, 0}, {20, 0, 0});
    const Shape high = Line({50, 10, 5}, {70, 10, 5});
    const auto bridge = BridgeCurve({low, 1.0}, {high, 0.0});
    ASSERT_TRUE(bridge.ok) << bridge.error;
    EXPECT_LT(Distance(At(bridge.value, 0), {20, 0, 0}), 1e-9);
    EXPECT_LT(Distance(At(bridge.value, 1), {50, 10, 5}), 1e-9);
    const Vec3 near = At(bridge.value, 0.01);
    EXPECT_GT(near.x, 20.2);
    EXPECT_LT(std::hypot(near.y, near.z), 1e-3) << "it goes on straight";
    EXPECT_NEAR(BendNear(bridge.value, false), 0.0, 2e-3);
    const auto path = AsPath(bridge.value);
    EXPECT_TRUE(path.ok) << path.error;

    const auto straight = BridgeCurve({low, 1.0, false, Smoothness::Touching}, {high, 0.0, false, Smoothness::Touching});
    ASSERT_TRUE(straight.ok) << straight.error;
    EXPECT_NEAR(LengthOf(straight.value), std::sqrt(900.0 + 100.0 + 25.0), 1e-6);
    const auto wide = BridgeCurve({low, 1.0, false, Smoothness::Tangent, 3.0}, {high, 0.0, false, Smoothness::Tangent, 3.0});
    ASSERT_TRUE(wide.ok) << wide.error;
    EXPECT_GT(LengthOf(wide.value), LengthOf(straight.value) + 4.0);
}

TEST(BridgeCurveTest, KeepsTheBendOfACircle) {
    const auto rod = KernelAdapter::MakeCylinder(10.0, 30.0, {});
    ASSERT_TRUE(rod.ok);
    std::optional<Shape> circle;
    for (const auto& edge : KernelAdapter::EnumerateEdges(rod.value)) {
        if (std::abs(edge.length - 20.0 * std::numbers::pi) < 1e-3 && !circle) {
            circle = EdgeAsLine(rod.value, edge.index).value;
        }
    }
    ASSERT_TRUE(circle);
    const double height = At(*circle, 0.0).z;
    const Shape line = Line({60, 40, height}, {60, 80, height});
    for (const bool turned : {false, true}) {
        for (const auto smooth : {Smoothness::Curvature, Smoothness::Flowing}) {
            const auto bridge = BridgeCurve({*circle, 0.25, turned, smooth}, {line, 0.0, false, smooth});
            ASSERT_TRUE(bridge.ok) << bridge.error;
            EXPECT_NEAR(BendNear(bridge.value, false), 0.1, 0.01);
            EXPECT_NEAR(BendNear(bridge.value, true), 0.0, 0.01);
            EXPECT_NEAR(At(bridge.value, 0.3).z, height, 1e-9) << "it stays in the plane of both";
        }
    }
}

TEST(BridgeCurveTest, RefusesWhatCannotWork) {
    const Shape line = Line({0, 0, 0}, {20, 0, 0});
    EXPECT_FALSE(BridgeCurve({line, 1.0}, {line, 1.0}).ok) << "both ends at one place";
    EXPECT_FALSE(BridgeCurve({line, 1.5}, {line, 0.0}).ok);
    EXPECT_FALSE(BridgeCurve({line, 1.0, false, Smoothness::Tangent, 9.0}, {line, 0.0}).ok);
    EXPECT_FALSE(BridgeCurve({{}, 1.0}, {line, 0.0}).ok);
    EXPECT_FALSE(EdgeAsLine(line, 7).ok);
    const auto loop = BridgeCurve({line, 1.0}, {line, 0.0});
    ASSERT_TRUE(loop.ok) << loop.error;
    EXPECT_GT(LengthOf(loop.value), 20.0) << "from the end of a line around to its start";
}
