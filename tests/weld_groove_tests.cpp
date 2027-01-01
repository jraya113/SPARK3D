// Groove welds: the cuts in the parts and the solids that fill them, compared with volumes worked out by hand.
#include "spark3d/kernel/sketch_profile.hpp"
#include "weld_test_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::weld_tests;
constexpr double kPi = std::numbers::pi;
constexpr double kLong = 100.0;

/// Two plates, 10 thick, that meet at x = 0 with a gap.
struct Plates {
    explicit Plates(double gap = 0.0, double thick = 10.0)
        : left(Box({-60, 0, 0}, {60, kLong, thick})),
          right(Box({gap, 0, 0}, {60, kLong, thick})) {}
    Shape left;
    Shape right;
};

double Tan(double degrees) {
    return std::tan(degrees * kPi / 180.0);
}

/// Makes the weld and checks what every one must be: valid, beside the parts, and without a hole between them.
GrooveWeld Make(const WeldFaces& first, const WeldFaces& second, const GrooveBead& bead, bool closes = true) {
    const auto made = MakeGrooveBead(first, second, bead);
    EXPECT_TRUE(made) << made.error;
    if (!made) {
        return {};
    }
    const Shape one = made.value.first.IsNull() ? first.body : made.value.first;
    const Shape two = made.value.second.IsNull() ? second.body : made.value.second;
    for (const auto& shape : {one, two, made.value.bead.shape}) {
        EXPECT_TRUE(KernelAdapter::Validate(shape).isValid);
    }
    for (const auto& part : {one, two}) {
        const auto common = KernelAdapter::Boolean(made.value.bead.shape, part, BooleanOp::Common);
        EXPECT_LT(common ? Volume(common.value) : 0.0, 1.0e-3);
    }
    const Shape whole = Combined(Combined(one, made.value.bead.shape, BooleanOp::Fuse), two, BooleanOp::Fuse);
    EXPECT_NEAR(Volume(whole), Volume(one) + Volume(two) + Volume(made.value.bead.shape), 1.0e-2);
    if (closes) {
        EXPECT_EQ(KernelAdapter::Validate(whole).solidCount, 1);
    }
    return made.value;
}
GrooveWeld MakeBetween(const Plates& plates, const GrooveBead& bead) {
    return Make(Face(plates.left, {0, 0, 1}), Face(plates.right, {0, 0, 1}), bead);
}

TEST(WeldGrooveTest, EndsAtTheSlantingEndsOfThePlates) {
    const auto plate = [](double from, double to) {
        return Pushed({{from, 0.5 * from}, {to, 0.5 * to}, {to, kLong + 0.5 * to}, {from, kLong + 0.5 * from}}, {0, 0, 10});
    };
    GrooveBead bead;
    bead.rootGap = 2.0;
    bead.rootFace = 2.0;
    const double area = 10.0 * 2.0 + 64.0 * Tan(30.0);
    for (const double gap : {0.0, 2.0}) {
        const Shape left = plate(-60.0, 0.0);
        const Shape right = plate(gap, 60.0);
        const auto made = Make(Face(left, {0, 0, 1}), Face(right, {0, 0, 1}), bead);
        const Shape whole = Pushed({{-60, -30}, {60, 30}, {60, kLong + 30}, {-60, kLong - 30}}, {0, 0, 40}, {{0, 0, -10}});
        EXPECT_LT(BesideOf(made.bead.shape, whole), 0.01) << gap;
        EXPECT_GT(Volume(made.bead.shape), 0.93 * area * kLong) << gap;
    }
}

TEST(WeldGrooveTest, CutsAndFillsAV) {
    GrooveBead bead;
    bead.rootGap = 2.0;
    bead.rootFace = 2.0;
    const double area = 10.0 * 2.0 + 64.0 * Tan(30.0);
    for (const double gap : {2.0, 0.0}) { // Plates that touch get shorter by half of the root gap each
        const Plates plates(gap);
        const auto made = MakeBetween(plates, bead);
        EXPECT_NEAR(Volume(made.bead.shape), kLong * area, 1.0e-2);
        const double removed = Volume(plates.left) - Volume(made.first);
        EXPECT_NEAR(removed, kLong * (32.0 * Tan(30.0) + (2.0 - gap) * 5.0), 1.0e-2);
        EXPECT_NEAR(made.bead.length, kLong, 1.0e-6);
        EXPECT_NEAR(made.thickness, 10.0, 1.0e-6);
        EXPECT_FALSE(made.wasPrepared);
        EXPECT_FALSE(made.firstHistory.faces.empty());
    }
}

TEST(WeldGrooveTest, StandsProud) {
    GrooveBead bead;
    bead.rootGap = 2.0;
    bead.rootFace = 2.0;
    bead.bulge = 1.5;
    const double half = 1.0 + 8.0 * Tan(30.0);
    const double radius = (half * half + 2.25) / 3.0;
    const double angle = 2.0 * std::asin(half / radius);
    const double area = 20.0 + 64.0 * Tan(30.0) + 0.5 * radius * radius * (angle - std::sin(angle));
    const auto made = MakeBetween(Plates(2.0), bead);
    EXPECT_NEAR(Volume(made.bead.shape), kLong * area, 1.0e-2);
}

TEST(WeldGrooveTest, GoesPartOfTheWay) {
    GrooveBead bead;
    bead.depth = 6.0;
    const auto made = MakeBetween(Plates(), bead);
    EXPECT_NEAR(Volume(made.bead.shape), kLong * 36.0 * Tan(30.0), 1.0e-2);
}

TEST(WeldGrooveTest, FillsASquareGap) {
    GrooveBead bead;
    bead.shape = GrooveShape::Square;
    const Plates plates(3.0);
    EXPECT_NEAR(Volume(MakeBetween(plates, bead).bead.shape), kLong * 30.0, 1.0e-3);
    EXPECT_TRUE(MakeBetween(plates, bead).first.IsNull()); // Nothing to cut
    EXPECT_FALSE(MakeGrooveBead(Face(Plates().left, {0, 0, 1}), Face(Plates().right, {0, 0, 1}), bead));
    bead.mostGap = 2.0;
    EXPECT_FALSE(MakeGrooveBead(Face(plates.left, {0, 0, 1}), Face(plates.right, {0, 0, 1}), bead));
}

TEST(WeldGrooveTest, CutsAUAndAJ) {
    GrooveBead bead;
    bead.shape = GrooveShape::U;
    bead.angleDegrees = 20.0;
    bead.rootGap = 1.0;
    bead.rootFace = 3.0;
    const double thick = 20.0;
    const double r = 6.0;
    const double slope = 17.0;
    const double angle = kPi / 18.0;
    const double endX = r * std::cos(angle);
    const double endY = slope - r + r * std::sin(angle);
    const auto made = MakeBetween(Plates(1.0, thick), bead);
    const double measured = Volume(made.bead.shape) / kLong - thick;
    // One side of the groove, added up in thin strips.
    double strips = 0.0;
    constexpr int kStrips = 200000;
    for (int i = 0; i < kStrips; ++i) {
        const double y = slope * (i + 0.5) / kStrips;
        const double width = y > endY ? std::sqrt(std::max(0.0, r * r - (y - slope + r) * (y - slope + r))) : endX + (endY - y) * std::tan(angle);
        strips += width * slope / kStrips;
    }
    EXPECT_NEAR(measured, 2.0 * strips, 1.0e-2);

    bead.shape = GrooveShape::J;
    bead.angleDegrees = 10.0;
    EXPECT_NEAR(Volume(MakeBetween(Plates(1.0, thick), bead).bead.shape) / kLong - thick, strips, 1.0e-2);
}

TEST(WeldGrooveTest, GoesInFromBothSides) {
    GrooveBead bead;
    bead.bothSides = true;
    bead.rootGap = 2.0;
    bead.rootFace = 2.0;
    const auto open = MakeBetween(Plates(2.0, 20.0), bead);
    EXPECT_NEAR(Volume(open.bead.shape), kLong * (40.0 + 2.0 * 81.0 * Tan(30.0)), 1.0e-2);
    EXPECT_EQ(KernelAdapter::Validate(open.bead.shape).solidCount, 1);
    bead.rootGap = 0.0;
    const auto closed = MakeBetween(Plates(0.0, 20.0), bead);
    EXPECT_NEAR(Volume(closed.bead.shape), kLong * 2.0 * 81.0 * Tan(30.0), 1.0e-2);
    EXPECT_EQ(KernelAdapter::Validate(closed.bead.shape).solidCount, 2);
}

TEST(WeldGrooveTest, BevelsAWallOnAPlate) {
    const Shape plate = Box({-60, 0, -12}, {120, kLong, 12});
    const Shape wall = Box({0, 0, 0}, {10, kLong, 60});
    GrooveBead bead;
    bead.shape = GrooveShape::Bevel;
    bead.angleDegrees = 45.0;
    bead.rootFace = 2.0;
    for (const bool plateFirst : {false, true}) {
        const auto side = Face(wall, {-1, 0, 0});
        const auto top = Face(plate, {0, 0, 1});
        const auto made = plateFirst ? Make(top, side, bead) : Make(side, top, bead);
        EXPECT_NEAR(Volume(made.bead.shape), kLong * 32.0, 1.0e-2);
        EXPECT_TRUE((plateFirst ? made.first : made.second).IsNull()); // The plate stays as it is
    }
    bead.rootGap = 2.0; // Takes 2 mm off the wall
    const auto made = Make(Face(wall, {-1, 0, 0}), Face(plate, {0, 0, 1}), bead);
    EXPECT_NEAR(Volume(made.bead.shape), kLong * 52.0, 1.0e-2);
    bead.shape = GrooveShape::V;
    EXPECT_FALSE(MakeGrooveBead(Face(wall, {-1, 0, 0}), Face(plate, {0, 0, 1}), bead));
}

TEST(WeldGrooveTest, FillsAGrooveThatIsThere) {
    const double wide = 1.0 + 8.0 * Tan(30.0);
    const auto bevelled = [&](double turn) {
        const auto face = KernelAdapter::MakePolygonFace({{turn * 1.0, 0}, {turn * 1.0, 2}, {turn * wide, 10}, {turn * 60, 10}, {turn * 60, 0}},
                                                         {{0, kLong, 0}, {0, -1, 0}, {1, 0, 0}});
        const auto made = face ? ExtrudeFaces(face.value, {0, -kLong, 0}) : face;
        EXPECT_TRUE(made) << made.error;
        return made.value;
    };
    GrooveBead bead;
    bead.shape = GrooveShape::Square; // The shape does not matter then
    const auto made = Make(Face(bevelled(-1), {0, 0, 1}), Face(bevelled(1), {0, 0, 1}), bead);
    EXPECT_TRUE(made.wasPrepared);
    EXPECT_TRUE(made.first.IsNull());
    EXPECT_NEAR(Volume(made.bead.shape), kLong * (20.0 + 64.0 * Tan(30.0)), 1.0e-2);
}

TEST(WeldGrooveTest, GoesAroundPipes) {
    const auto pipe = [](double from) { return Combined(Rod(50, 100, {{from, 0, 0}, {1, 0, 0}}), Rod(42, 100, {{from, 0, 0}, {1, 0, 0}}), BooleanOp::Cut); };
    GrooveBead bead;
    bead.rootGap = 2.0;
    bead.rootFace = 2.0;
    const auto made = Make(Face(pipe(-100), {}), Face(pipe(2), {}), bead);
    EXPECT_TRUE(made.bead.isClosed);
    EXPECT_NEAR(made.bead.length, 100.0 * kPi, 1.0e-3);
    const double slopes = 36.0 * Tan(30.0);
    EXPECT_NEAR(Volume(made.bead.shape), 2.0 * kPi * (2.0 * 8.0 * 46.0 + slopes * (50.0 - 2.0)), 1.0e-1);
}

TEST(WeldGrooveTest, GoesAroundSquareTubes) {
    const auto tube = [](double from) { return Combined(Box({from, -30, -30}, {100, 60, 60}), Box({from, -22, -22}, {100, 44, 44}), BooleanOp::Cut); };
    GrooveBead bead;
    bead.rootGap = 2.0;
    bead.rootFace = 2.0;
    bead.allAround = true;
    const auto made = Make(Face(tube(-100), {0, 0, 1}), Face(tube(2), {0, 0, 1}), bead);
    EXPECT_TRUE(made.bead.isClosed);
    EXPECT_NEAR(made.bead.length, 240.0, 1.0e-6);
    EXPECT_EQ(KernelAdapter::Validate(made.bead.shape).solidCount, 1);
    // The middle of each part of the section goes around on a square of its own.
    EXPECT_NEAR(Volume(made.bead.shape), 2.0 * 8.0 * 4.0 * 52.0 + 36.0 * Tan(30.0) * 4.0 * (60.0 - 4.0), 1.0e-1);
}

TEST(WeldGrooveTest, LeavesThePartsAlone) {
    GrooveBead bead;
    bead.rootGap = 2.0;
    bead.cutsParts = false;
    const auto made = Make(Face(Plates(2.0).left, {0, 0, 1}), Face(Plates(2.0).right, {0, 0, 1}), bead);
    EXPECT_TRUE(made.first.IsNull());
    EXPECT_NEAR(Volume(made.bead.shape), kLong * 20.0, 1.0e-2); // Only what is free
}

TEST(WeldGrooveTest, RefusesWhatCannotBe) {
    const Plates plates;
    const auto fails = [&](const GrooveBead& bead) { return !MakeGrooveBead(Face(plates.left, {0, 0, 1}), Face(plates.right, {0, 0, 1}), bead).ok; };
    GrooveBead bead;
    bead.angleDegrees = 0.0;
    EXPECT_TRUE(fails(bead));
    bead = {};
    bead.rootFace = 10.0;
    EXPECT_TRUE(fails(bead));
    bead = {};
    bead.shape = GrooveShape::U;
    bead.rootRadius = 12.0;
    EXPECT_TRUE(fails(bead));
    bead = {};
    bead.rootGap = -1.0;
    EXPECT_TRUE(fails(bead));
    EXPECT_FALSE(MakeGrooveBead(Face(plates.left, {0, 0, 1}), Face(plates.left, {0, 0, 1}), {}));
    EXPECT_FALSE(MakeGrooveBead(Face(plates.left, {0, 0, 1}), Face(plates.right, {0, 0, -1}), {}));
}

} // namespace
