// Plug, slot, edge, flare, spot and seam welds, compared with volumes worked out by hand.
#include "spark3d/kernel/weld_others.hpp"
#include "weld_test_shapes.hpp"

#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::weld_tests;
constexpr double kPi = std::numbers::pi;

const Shape& Plate() {
    static const Shape kPlate = Box({-100, -100, -10}, {200, 200, 10});
    return kPlate;
}

template <typename Made>
void ExpectGood(const Made& made, std::initializer_list<Shape> parts) {
    ASSERT_TRUE(made) << made.error;
    EXPECT_TRUE(KernelAdapter::Validate(made.value.shape).isValid);
    for (const auto& part : parts) {
        const auto common = KernelAdapter::Boolean(made.value.shape, part, BooleanOp::Common);
        EXPECT_LT(common ? Volume(common.value) : 0.0, 1.0e-3);
    }
}

TEST(WeldOtherTest, PlugsAHole) {
    const Shape sheet = Combined(Box({-40, -40, 0}, {80, 80, 6}), Rod(8, 6), BooleanOp::Cut);
    const auto whole = MakePlugBead(Face(sheet, {}), Face(Plate(), {0, 0, 1}), 0.0, 0.0);
    ExpectGood(whole, {sheet, Plate()});
    EXPECT_NEAR(Volume(whole.value.shape), kPi * 64.0 * 6.0, 1.0e-3);
    const auto part = MakePlugBead(Face(sheet, {}), Face(Plate(), {0, 0, 1}), 4.0, 0.0);
    ExpectGood(part, {sheet, Plate()});
    EXPECT_NEAR(Volume(part.value.shape), kPi * 64.0 * 4.0, 1.0e-3);
    EXPECT_FALSE(MakePlugBead(Face(sheet, {1, 0, 0}), Face(sheet, {0, 0, 1}), 0.0, 0.0));
}

TEST(WeldOtherTest, FillsASlot) {
    const Shape cutter = Combined(Combined(Box({-15, -5, 0}, {30, 10, 6}), Rod(5, 6, {{-15, 0, 0}, {0, 0, 1}}), BooleanOp::Fuse), Rod(5, 6, {{15, 0, 0}, {0, 0, 1}}), BooleanOp::Fuse);
    const Shape sheet = Combined(Box({-40, -40, 0}, {80, 80, 6}), cutter, BooleanOp::Cut);
    const auto made = MakePlugBead(Face(sheet, {}), Face(Plate(), {0, 0, 1}), 0.0, 0.0);
    ExpectGood(made, {sheet, Plate()});
    EXPECT_NEAR(Volume(made.value.shape), (300.0 + kPi * 25.0) * 6.0, 1.0e-2);
}

TEST(WeldOtherTest, GoesOnTopOfTwoEdges) {
    const Shape left = Box({-5, 0, 0}, {5, 100, 40});
    const Shape right = Box({0, 0, 0}, {5, 100, 40});
    CapBead bead;
    const auto made = MakeCapBead(Face(left, {0, 0, 1}), Face(right, {0, 0, 1}), bead);
    ExpectGood(made, {left, right});
    const double radius = (16.0 + 4.0) / 4.0;
    const double angle = 2.0 * std::asin(4.0 / radius);
    EXPECT_NEAR(Volume(made.value.shape), 100.0 * 0.5 * radius * radius * (angle - std::sin(angle)), 1.0e-2);
    bead.height = 5.0;
    EXPECT_FALSE(MakeCapBead(Face(left, {0, 0, 1}), Face(right, {0, 0, 1}), bead));
}

TEST(WeldOtherTest, FillsBesideABar) {
    const Shape bar = Rod(10, 80, {{-40, 0, 10}, {1, 0, 0}});
    const auto made = MakeFlareBead(Face(bar, {}), Face(Plate(), {0, 0, 1}), 6.0, 0.0, false);
    ExpectGood(made, {bar, Plate()});
    // Under the bar, from 4 to 10 beside its middle: the height is 10 - sqrt(100 - x2).
    const auto under = [](double x) { return 0.5 * (x * std::sqrt(100.0 - x * x) + 100.0 * std::asin(x / 10.0)); };
    const double area = 60.0 - (under(10.0) - under(4.0));
    EXPECT_NEAR(Volume(made.value.shape), 80.0 * area, 1.0e-2);
    const auto both = MakeFlareBead(Face(Plate(), {0, 0, 1}), Face(bar, {}), 6.0, 0.0, true);
    ExpectGood(both, {bar, Plate()});
    EXPECT_NEAR(Volume(both.value.shape), 160.0 * area, 1.0e-2);

    const Shape other = Rod(10, 60, {{-40, 20, 10}, {1, 0, 0}});
    const auto between = MakeFlareBead(Face(bar, {}), Face(other, {}), 6.0, 0.0, false);
    ExpectGood(between, {bar, other});
    EXPECT_NEAR(Volume(between.value.shape), 60.0 * 2.0 * area, 1.0e-2);
    EXPECT_FALSE(MakeFlareBead(Face(bar, {}), Face(Plate(), {0, 0, 1}), 12.0, 0.0, false));
    EXPECT_FALSE(MakeFlareBead(Face(bar, {}), Face(Plate(), {1, 0, 0}), 6.0, 0.0, false));
}

TEST(WeldOtherTest, MeltsSheetsTogether) {
    const Shape lower = Box({0, 0, 0}, {100, 40, 2});
    const Shape upper = Box({0, 0, 2}, {100, 40, 1.5});
    FusedBead bead;
    bead.spots = {{20, 20, 3.5}, {60, 20, 3.5}}; // On top of the upper sheet
    bead.width = 5.0;
    const auto made = MakeFusedBead(lower, upper, bead);
    ASSERT_TRUE(made) << made.error;
    EXPECT_NEAR(Volume(made.value.bead.shape), 2.0 * kPi * 6.25 * 1.75, 1.0e-3);
    // Nothing is added: the parts lose what the spots have.
    EXPECT_NEAR(Volume(made.value.first) + Volume(made.value.second) + Volume(made.value.bead.shape), Volume(lower) + Volume(upper), 1.0e-3);
    EXPECT_FALSE(made.value.firstHistory.faces.empty());

    bead.spots.clear();
    bead.lines = {{Vec3{10, 20, 3.5}, Vec3{90, 20, 3.5}}};
    bead.depth = 0.5;
    const auto seam = MakeFusedBead(lower, upper, bead);
    ASSERT_TRUE(seam) << seam.error;
    EXPECT_NEAR(Volume(seam.value.bead.shape), 80.0 * 5.0, 1.0e-3);
    EXPECT_NEAR(seam.value.bead.length, 80.0, 1.0e-6);
    bead.lines = {{Vec3{10, 80, 3.5}, Vec3{90, 80, 3.5}}};
    EXPECT_FALSE(MakeFusedBead(lower, upper, bead));
    EXPECT_FALSE(MakeFusedBead(lower, upper, {}));
}

} // namespace
