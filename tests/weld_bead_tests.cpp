// The solids of fillet welds, compared with volumes worked out by hand.
#include "spark3d/kernel/shape_placement.hpp"
#include "weld_test_shapes.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace {

using namespace spark3d::weld_tests;
constexpr double kPi = std::numbers::pi;

/// Makes the weld and checks what every weld must be: valid, and beside both parts instead of in them.
WeldBead Make(const WeldFaces& first, const WeldFaces& second, const FilletBead& bead) {
    const auto made = MakeFilletBead(first, second, bead);
    EXPECT_TRUE(made) << made.error;
    if (!made) {
        return {};
    }
    EXPECT_TRUE(KernelAdapter::Validate(made.value.shape).isValid);
    for (const auto& part : {first.body, second.body}) {
        const auto common = KernelAdapter::Boolean(made.value.shape, part, BooleanOp::Common);
        EXPECT_LT(common ? Volume(common.value) : 0.0, 1.0e-3);
    }
    return made.value;
}

const Shape& Plate() {
    static const Shape kPlate = Box({-100, -100, -10}, {200, 200, 10});
    return kPlate;
}

TEST(WeldBeadTest, GoesStraightAlongAWall) {
    const Shape wall = Box({-50, 0, 0}, {100, 8, 60});
    const auto bead = Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), {});
    EXPECT_NEAR(Volume(bead.shape), 100.0 * 18.0, 1.0e-3);
    EXPECT_NEAR(bead.length, 100.0, 1.0e-6);
    EXPECT_FALSE(bead.isClosed);
    EXPECT_FALSE(bead.standsOver);
    EXPECT_NEAR(bead.middle.x, 0.0, 1.0e-6);
}

TEST(WeldBeadTest, HasTwoLegsOrAThroat) {
    const Shape wall = Box({-50, 0, 0}, {100, 8, 60});
    FilletBead legs{8.0, 5.0};
    const auto uneven = Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), legs);
    EXPECT_NEAR(Volume(uneven.shape), 100.0 * 20.0, 1.0e-3);
    const auto box = KernelAdapter::ComputeBoundingBox(uneven.shape);
    ASSERT_TRUE(box);
    EXPECT_NEAR(box.value.max.z, 8.0, 1.0e-3);
    EXPECT_NEAR(box.value.min.y, -5.0, 1.0e-3);

    FilletBead throat;
    throat.firstLeg = 4.0;
    throat.isThroat = true;
    EXPECT_NEAR(Volume(Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), throat).shape), 100.0 * 16.0, 1.0e-3);
}

TEST(WeldBeadTest, StandsOutOrIsHollow) {
    const Shape wall = Box({-50, 0, 0}, {100, 8, 60});
    const double chord = 6.0 * std::numbers::sqrt2;
    const double height = 0.6;
    const double radius = (0.25 * chord * chord + height * height) / (2.0 * height);
    const double angle = 2.0 * std::asin(0.5 * chord / radius);
    const double segment = 0.5 * radius * radius * (angle - std::sin(angle));
    for (const double sign : {1.0, -1.0}) {
        FilletBead bead;
        bead.bulge = sign * height;
        EXPECT_NEAR(Volume(Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead).shape), 100.0 * (18.0 + sign * segment), 1.0e-2);
    }
}

TEST(WeldBeadTest, GoesAroundASquarePost) {
    const Shape post = Box({0, 0, 0}, {50, 50, 80});
    FilletBead bead;
    bead.allAround = true;
    const auto miter = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_TRUE(miter.isClosed);
    EXPECT_NEAR(miter.length, 200.0, 1.0e-6);
    EXPECT_NEAR(Volume(miter.shape), 200.0 * 18.0 + 4.0 * 216.0 / 3.0, 1.0e-2);
    EXPECT_EQ(KernelAdapter::Validate(miter.shape).solidCount, 1);

    bead.corner = WeldCorner::Round;
    const auto round = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_NEAR(Volume(round.shape), 200.0 * 18.0 + kPi * 216.0 / 3.0, 1.0e-2);
    EXPECT_EQ(KernelAdapter::Validate(round.shape).solidCount, 1);
}

TEST(WeldBeadTest, MeetsItselfInAnInsideCorner) {
    const Shape post = Combined(Box({0, 0, 0}, {60, 20, 80}), Box({0, 0, 0}, {20, 60, 80}), BooleanOp::Fuse);
    FilletBead bead;
    bead.allAround = true;
    const auto miter = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_NEAR(Volume(miter.shape), 240.0 * 18.0 + 4.0 * 216.0 / 3.0, 1.0e-2); // Five corners outside and one inside
    bead.corner = WeldCorner::Round;
    const auto round = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_NEAR(Volume(round.shape), 240.0 * 18.0 + (1.25 * kPi - 1.0) * 216.0 / 3.0, 1.0e-2);
}

TEST(WeldBeadTest, FollowsRoundedCorners) {
    FilletSpec rounds;
    rounds.radius = 8.0;
    const Shape block = Box({0, 0, 0}, {50, 50, 80});
    for (const auto& edge : KernelAdapter::EnumerateEdges(block)) {
        if (std::abs(edge.end.z - edge.start.z) > 1.0) {
            rounds.edgeIndices.push_back(edge.index);
        }
    }
    const auto post = KernelAdapter::FilletEdges(block, rounds);
    ASSERT_TRUE(post) << post.error;
    FilletBead bead;
    bead.allAround = true;
    const auto made = Make(Face(post.value, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_TRUE(made.isClosed);
    EXPECT_NEAR(made.length, 4.0 * 34.0 + 16.0 * kPi, 1.0e-3);
    EXPECT_NEAR(Volume(made.shape), 18.0 * (4.0 * 34.0 + 2.0 * kPi * 10.0), 1.0e-2);
    bead.spans = {60, 0, 0, false}; // One piece on the whole smooth ring, over a rounded corner
    const auto piece = Make(Face(post.value, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_NEAR(piece.length, 60.0, 1.0e-3);
    EXPECT_EQ(KernelAdapter::Validate(piece.shape).solidCount, 1);
}

TEST(WeldBeadTest, StandsOutAtCornersToo) {
    const Shape post = Box({0, 0, 0}, {50, 50, 80});
    const Shape run = Rod(60, 300, {{-150, 0, 0}, {1, 0, 0}});
    const Shape onPipe = Combined(Box({-20, -20, 0}, {40, 40, 120}), run, BooleanOp::Cut);
    for (const auto corner : {WeldCorner::Miter, WeldCorner::Round}) {
        FilletBead bead;
        bead.allAround = true;
        bead.corner = corner;
        const double flat = Volume(Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead).shape);
        bead.bulge = 0.6;
        const auto made = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
        EXPECT_EQ(KernelAdapter::Validate(made.shape).solidCount, 1);
        EXPECT_GT(Volume(made.shape), flat + 200.0 * 3.3);
        EXPECT_LT(Volume(made.shape), flat + 240.0 * 3.6);
        EXPECT_EQ(KernelAdapter::Validate(Make(Face(onPipe, {1, 0, 0}), Face(run, {}), bead).shape).solidCount, 1);
    }
}

TEST(WeldBeadTest, StaysOnTheChosenFace) {
    const Shape post = Box({0, 0, 0}, {50, 50, 80});
    const auto bead = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), {});
    EXPECT_NEAR(bead.length, 50.0, 1.0e-6);
    EXPECT_NEAR(Volume(bead.shape), 50.0 * 18.0, 1.0e-3);
}

TEST(WeldBeadTest, GoesAroundARod) {
    const Shape rod = Rod(20, 60);
    const auto bead = Make(Face(rod, {}), Face(Plate(), {0, 0, 1}), {});
    EXPECT_TRUE(bead.isClosed);
    EXPECT_NEAR(bead.length, 40.0 * kPi, 1.0e-4);
    EXPECT_NEAR(Volume(bead.shape), 2.0 * kPi * 22.0 * 18.0, 1.0e-2); // Pappus: the middle of the triangle is at 20 + 6 / 3
}

TEST(WeldBeadTest, GoesOnBothSides) {
    const Shape wall = Box({-50, 0, 0}, {100, 8, 60});
    FilletBead bead;
    bead.bothSides = true;
    for (const bool plateFirst : {false, true}) {
        const auto side = Face(wall, {0, -1, 0});
        const auto top = Face(Plate(), {0, 0, 1});
        const auto made = plateFirst ? Make(top, side, bead) : Make(side, top, bead);
        EXPECT_NEAR(made.length, 200.0, 1.0e-6);
        EXPECT_NEAR(Volume(made.shape), 200.0 * 18.0, 1.0e-3);
    }
    FilletBead uneven{10.0, 5.0};
    uneven.bothSides = true;
    const auto swapped = Make(Face(Plate(), {0, 0, 1}), Face(wall, {0, -1, 0}), uneven); // 10 on the plate
    const auto box = KernelAdapter::ComputeBoundingBox(swapped.shape);
    ASSERT_TRUE(box);
    EXPECT_NEAR(box.value.max.z, 5.0, 1.0e-3);
    const Shape tube = Combined(Rod(30, 60), Rod(24, 60), BooleanOp::Cut);
    EXPECT_NEAR(Volume(Make(Face(tube, {}), Face(Plate(), {0, 0, 1}), bead).shape), 2.0 * kPi * (32.0 + 22.0) * 18.0, 1.0e-2);
    // Around a square tube, inside and outside. A solid post has no inside.
    bead.allAround = true;
    const Shape square = Combined(Box({0, 0, 0}, {50, 50, 80}), Box({5, 5, 0}, {40, 40, 80}), BooleanOp::Cut);
    const auto around = Make(Face(square, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_TRUE(around.isClosed);
    EXPECT_NEAR(Volume(around.shape), 200.0 * 18.0 + 4.0 * 72.0 + 160.0 * 18.0 - 4.0 * 72.0, 1.0e-2);
    const Shape post = Box({0, 0, 0}, {50, 50, 80});
    EXPECT_NEAR(Make(Face(Plate(), {0, 0, 1}), Face(post, {1, 0, 0}), bead).length, 200.0, 1.0e-6); // The plate picked first
}

TEST(WeldBeadTest, FillsAGapUpToALimit) {
    const Shape wall = Box({-50, 0, 1}, {100, 8, 60});
    FilletBead bead;
    EXPECT_FALSE(MakeFilletBead(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead));
    bead.mostGap = 0.5;
    EXPECT_FALSE(MakeFilletBead(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead));
    bead.mostGap = 2.0;
    const auto made = Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_NEAR(made.gap, 1.0, 1.0e-6);
    EXPECT_NEAR(Volume(made.shape), 100.0 * 0.5 * 7.0 * 6.0, 1.0e-3); // The leg on the wall starts at the wall

    const Shape rod = Rod(20, 60, {{0, 0, 1}, {0, 0, 1}});
    EXPECT_NEAR(Volume(Make(Face(rod, {}), Face(Plate(), {0, 0, 1}), bead).shape), 2.0 * kPi * 22.0 * 21.0, 1.0e-2);
}

TEST(WeldBeadTest, ComesInPieces) {
    const Shape wall = Box({-50, 0, 0}, {100, 8, 60});
    FilletBead bead;
    bead.spans = {20, 40, 0, false};
    const auto pieces = Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_EQ(KernelAdapter::Validate(pieces.shape).solidCount, 3);
    EXPECT_NEAR(pieces.length, 60.0, 1.0e-6);
    EXPECT_NEAR(Volume(pieces.shape), 60.0 * 18.0, 1.0e-3);
    bead.bothSides = true;
    EXPECT_NEAR(Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead).length, 120.0, 1.0e-6);
    bead.spans.staggered = true;
    EXPECT_NEAR(Make(Face(wall, {0, -1, 0}), Face(Plate(), {0, 0, 1}), bead).length, 100.0, 1.0e-6); // The third one would be past the end
    bead.bothSides = false;

    bead.spans = {20, 40, 2, false};
    bead.allAround = true;
    const Shape post = Box({0, 0, 0}, {90, 90, 80});
    const auto around = Make(Face(post, {1, 0, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_EQ(KernelAdapter::Validate(around.shape).solidCount, 8);
    const auto onRod = Make(Face(Rod(30, 60), {}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_EQ(KernelAdapter::Validate(onRod.shape).solidCount, 2);
    EXPECT_NEAR(onRod.length, 40.0, 1.0e-4);
}

TEST(WeldBeadTest, GoesAroundAPostThatLeans) {
    // A square post that leans by 30 degrees and is cut level at the plate. Its four sides meet the plate at
    // 90, 90, 60 and 120 degrees.
    const Shape block = Box({-20, -20, -60}, {40, 40, 160});
    const auto leaning = PlaceOnFrame(block, {{0, 0, 0}, {std::sin(kPi / 6.0), 0, std::cos(kPi / 6.0)}, {std::cos(kPi / 6.0), 0, -std::sin(kPi / 6.0)}});
    ASSERT_TRUE(leaning) << leaning.error;
    const Shape post = Combined(leaning.value, Box({-200, -200, -200}, {400, 400, 200}), BooleanOp::Cut);
    FilletBead bead;
    bead.allAround = true;
    const auto made = Make(Face(post, {0, 1, 0}), Face(Plate(), {0, 0, 1}), bead);
    EXPECT_TRUE(made.isClosed);
    EXPECT_NEAR(made.length, 80.0 + 80.0 / std::cos(kPi / 6.0), 1.0e-3);
    EXPECT_EQ(KernelAdapter::Validate(made.shape).solidCount, 1);
    const double sides = 2.0 * 40.0 / std::cos(kPi / 6.0) * 18.0 + 2.0 * 40.0 * 18.0 * std::sin(kPi / 3.0);
    EXPECT_GT(Volume(made.shape), sides);
    EXPECT_LT(Volume(made.shape), sides * 1.12);
}

TEST(WeldBeadTest, FollowsTheSaddleBetweenTwoPipes) {
    const Shape run = Combined(Rod(40, 300, {{-150, 0, 0}, {1, 0, 0}}), Rod(35, 300, {{-150, 0, 0}, {1, 0, 0}}), BooleanOp::Cut);
    for (const double degrees : {90.0, 60.0}) {
        const double lean = degrees * kPi / 180.0;
        const Axis3 axis{{0, 0, 0}, {std::cos(lean), 0, std::sin(lean)}};
        const Shape branch = Combined(Combined(Rod(25, 150, axis), Rod(21, 150, axis), BooleanOp::Cut), Rod(40, 300, {{-150, 0, 0}, {1, 0, 0}}), BooleanOp::Cut);
        FilletBead bead;
        bead.firstLeg = 5.0;
        bead.allAround = true;
        const auto made = Make(Face(branch, {}), Face(run, {}), bead);
        EXPECT_TRUE(made.isClosed) << degrees;
        EXPECT_EQ(KernelAdapter::Validate(made.shape).solidCount, 1) << degrees;
        // The angle between the pipes changes all around, so the area across the weld does too.
        EXPECT_GT(Volume(made.shape), made.length * 12.5 * 0.75) << degrees;
        EXPECT_LT(Volume(made.shape), made.length * 12.5 * 1.35) << degrees;
    }
}

TEST(WeldBeadTest, GoesAroundASquareTubeOnAPipe) {
    const Shape run = Rod(60, 300, {{-150, 0, 0}, {1, 0, 0}});
    const Shape post = Combined(Box({-20, -20, 0}, {40, 40, 120}), run, BooleanOp::Cut);
    FilletBead bead;
    bead.firstLeg = 5.0;
    bead.allAround = true;
    const auto made = Make(Face(post, {1, 0, 0}), Face(run, {}), bead);
    EXPECT_TRUE(made.isClosed);
    EXPECT_EQ(KernelAdapter::Validate(made.shape).solidCount, 1);
    EXPECT_GT(Volume(made.shape), made.length * 12.5 * 0.8);
    EXPECT_LT(Volume(made.shape), made.length * 12.5 * 1.3);
}

TEST(WeldBeadTest, IsAsSmallAsTheFaceHasRoomFor) {
    const Shape strip = Box({-50, 0, 0}, {100, 40, 4}); // On top of the plate, and lower than the leg
    FilletBead wanted;
    wanted.firstLeg = 6.0;
    const auto bead = Make(Face(strip, {0, -1, 0}), Face(Plate(), {0, 0, 1}), wanted);
    EXPECT_TRUE(bead.standsOver);
    EXPECT_NEAR(Volume(bead.shape), 100.0 * 0.5 * 4.0 * 6.0, 1.0);
    EXPECT_LT(BesideOf(bead.shape, Box({-50, -50, 0}, {100, 100, 4})), 1.0e-3);
    wanted.firstLeg = 3.0;
    EXPECT_FALSE(Make(Face(strip, {0, -1, 0}), Face(Plate(), {0, 0, 1}), wanted).standsOver);
}

TEST(WeldBeadTest, EndsAtASlantingEdge) {
    // A block whose side crosses the round top of a disk away from its middle
    const Shape disk = Rod(60.0, 20.0);
    const Shape block = Box({-100, -100, 20}, {200, 140, 30});
    FilletBead wanted;
    wanted.firstLeg = 5.0;
    const auto bead = Make(Face(disk, {0, 0, 1}), Face(block, {0, 1, 0}), wanted);
    EXPECT_EQ(KernelAdapter::Validate(bead.shape).solidCount, 1);
    EXPECT_FALSE(bead.standsOver);
    EXPECT_LT(BesideOf(bead.shape, Rod(60.0, 100.0)), 1.0e-3);
    const double whole = bead.length * 12.5;
    EXPECT_NEAR(bead.length, 2.0 * std::sqrt(3600.0 - 1600.0), 0.01);
    EXPECT_NEAR(Volume(bead.shape), whole - 39.5, 0.3); // By hand: the corners beyond the rim, 19.7 at each end
    ASSERT_FALSE(bead.sections.empty());
    for (const auto& section : bead.sections) {
        EXPECT_GT(section.size, 0.0);
        for (const auto& toe : section.toes) {
            EXPECT_LT(std::hypot(toe.at.x, toe.at.y), 60.01);
        }
    }
}

TEST(WeldBeadTest, KeepsWhatIsOverBothFacesOfALeaningWall) {
    const Plane3 side{{-50, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    // First 60 degrees between the plate and the wall, then 120
    const Shape wall = Pushed({{0, 0}, {-34.641, 60}, {60, 60}, {60, 0}}, {100, 0, 0}, side);
    const Shape away = Pushed({{0, 0}, {34.641, 60}, {60, 60}, {60, 0}}, {100, 0, 0}, side);
    FilletBead wanted;
    wanted.firstLeg = 5.0;
    const double area = 0.5 * 25.0 * std::sin(kPi / 3.0); // The same for both
    EXPECT_NEAR(Volume(Make(Face(wall, {0, -0.8660254, -0.5}), Face(Plate(), {0, 0, 1}), wanted).shape), 100.0 * area, 0.1);
    EXPECT_NEAR(Volume(Make(Face(away, {0, -0.8660254, 0.5}), Face(Plate(), {0, 0, 1}), wanted).shape), 100.0 * area, 0.1);
}

TEST(WeldBeadTest, RefusesWhatCannotBe) {
    const Shape wall = Box({-50, 0, 0}, {100, 8, 60});
    const auto side = Face(wall, {0, -1, 0});
    const auto top = Face(Plate(), {0, 0, 1});
    FilletBead bead;
    bead.firstLeg = 0.0;
    EXPECT_FALSE(MakeFilletBead(side, top, bead));
    bead = {};
    bead.bulge = 5.0;
    EXPECT_FALSE(MakeFilletBead(side, top, bead));
    bead = {};
    bead.spans = {40, 20, 0, false};
    EXPECT_FALSE(MakeFilletBead(side, top, bead));
    EXPECT_FALSE(MakeFilletBead(Face(wall, {0, 0, 1}), top, {}));
    EXPECT_FALSE(MakeFilletBead({wall, {99}}, top, {}));
    EXPECT_FALSE(MakeFilletBead({}, top, {}));
}

} // namespace
