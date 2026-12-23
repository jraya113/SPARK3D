#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace {

using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;
using namespace spark3d::sheetmetal;

constexpr double kT = 2.0;
constexpr double kR = 2.0;
constexpr double kPi = std::numbers::pi;

Shape Plate(double x, double y, double z, double length, double width) {
    return spark3d::kernel::TranslateShape(KernelAdapter::MakeBox(length, width, kT).value, {x, y, z}).value;
}

/// A plate that stands up along X, between z = low and z = low + height.
Shape Wall(double x, double low, double height, double width) {
    return spark3d::kernel::TranslateShape(KernelAdapter::MakeBox(kT, width, height).value, {x, 0.0, low}).value;
}

int EdgeAt(const Shape& shape, const Vec3& middle) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        const Vec3 at{0.5 * (edge.start.x + edge.end.x), 0.5 * (edge.start.y + edge.end.y), 0.5 * (edge.start.z + edge.end.z)};
        if (std::hypot(at.x - middle.x, at.y - middle.y, at.z - middle.z) < 1.0e-3) {
            return edge.index;
        }
    }
    ADD_FAILURE() << "no edge at " << middle.x << ", " << middle.y << ", " << middle.z;
    return -1;
}

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

/// The one sheet that the join makes of the two.
Shape Joined(const Shape& first, const Shape& second, const SheetJoin& join) {
    const auto rest = [](const Shape& sheet, const Shape& cut) {
        return cut.IsNull() ? sheet : KernelAdapter::Boolean(sheet, cut, BooleanOp::Cut).value;
    };
    const auto one = KernelAdapter::Boolean(rest(first, join.removedFirst), join.added, BooleanOp::Fuse);
    const auto all = KernelAdapter::Boolean(one.value, rest(second, join.removedSecond), BooleanOp::Fuse);
    EXPECT_TRUE(all.ok) << all.error;
    const auto check = KernelAdapter::Validate(all.value);
    EXPECT_TRUE(check.isValid) << check.message;
    EXPECT_EQ(check.solidCount, 1);
    return all.value;
}

FlatPattern Flat(const Shape& sheet) {
    UnfoldOptions options;
    options.kFactor = 0.5;
    const auto development = SheetMetalEngine::Develop(sheet, options);
    EXPECT_TRUE(development.ok) << development.error;
    if (!development.ok) {
        return {};
    }
    const auto flat = SheetMetalEngine::MakeFlatPattern(development.value);
    EXPECT_TRUE(flat.ok) << flat.error;
    // With this K-factor the flat sheet has the volume of the folded one.
    EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(sheet), 1.0e-2 * Volume(sheet));
    return flat.value;
}

JoinSpec Edges(int first, int second, JoinShape shape = JoinShape::RightAngles) {
    JoinSpec spec;
    spec.firstEdge = first;
    spec.secondEdge = second;
    spec.radiusMm = kR;
    spec.shape = shape;
    return spec;
}

TEST(SheetMetalJoinTest, SheetsAtARightAngleGetOneBend) {
    const Shape floor = Plate(0.0, 0.0, 0.0, 60.0, 40.0);
    const Shape wall = Wall(70.0, 20.0, 30.0, 40.0);
    // Either side of each sheet can be picked.
    for (const double z : {0.0, kT}) {
        for (const double x : {70.0, 70.0 + kT}) {
            const auto join = SheetMetalEngine::JoinEdges(
                floor, wall, Edges(EdgeAt(floor, {60.0, 20.0, z}), EdgeAt(wall, {x, 20.0, 20.0})), SheetMetalRule{});
            ASSERT_TRUE(join.ok) << join.error;
            EXPECT_TRUE(join.value.removedFirst.IsNull());
            const Shape sheet = Joined(floor, wall, join.value);
            const auto box = KernelAdapter::ComputeBoundingBox(sheet).value;
            EXPECT_NEAR(box.max.x, 72.0, 1.0e-3);
            EXPECT_NEAR(box.min.z, 0.0, 1.0e-3);
            EXPECT_EQ(Flat(sheet).bends.size(), 1U);
        }
    }
}

TEST(SheetMetalJoinTest, SheetsThatTouchAreCutBackForTheBend) {
    const Shape floor = Plate(0.0, 0.0, 0.0, 60.0, 40.0);
    const Shape wall = Wall(60.0, 0.0, 30.0, 40.0);
    const auto join = SheetMetalEngine::JoinEdges(
        floor, wall, Edges(EdgeAt(floor, {60.0, 20.0, kT}), EdgeAt(wall, {62.0, 20.0, 0.0})), SheetMetalRule{});
    ASSERT_TRUE(join.ok) << join.error;
    EXPECT_FALSE(join.value.removedFirst.IsNull());
    EXPECT_FALSE(join.value.removedSecond.IsNull());
    const Shape sheet = Joined(floor, wall, join.value);
    const auto box = KernelAdapter::ComputeBoundingBox(sheet).value;
    EXPECT_NEAR(box.max.x, 62.0, 1.0e-3);
    EXPECT_NEAR(box.max.z, 30.0, 1.0e-3);
    EXPECT_EQ(Flat(sheet).bends.size(), 1U);
}

TEST(SheetMetalJoinTest, ANarrowSheetLeavesReliefsInTheWideOne) {
    const Shape floor = Plate(0.0, -20.0, 0.0, 60.0, 80.0);
    const Shape wall = Wall(60.0, 0.0, 30.0, 40.0);
    JoinSpec spec = Edges(EdgeAt(floor, {60.0, 20.0, kT}), EdgeAt(wall, {60.0, 20.0, 0.0}));
    const auto with = SheetMetalEngine::JoinEdges(floor, wall, spec, SheetMetalRule{});
    ASSERT_TRUE(with.ok) << with.error;
    spec.relief = BendReliefType::None;
    const auto without = SheetMetalEngine::JoinEdges(floor, wall, spec, SheetMetalRule{});
    ASSERT_TRUE(without.ok) << without.error;
    EXPECT_GT(Volume(with.value.removedFirst), Volume(without.value.removedFirst) + 1.0);
    EXPECT_EQ(Flat(Joined(floor, wall, with.value)).bends.size(), 1U);
}

TEST(SheetMetalJoinTest, SheetsAtDifferentHeightsGetTwoBends) {
    const Shape low = Plate(0.0, 0.0, 0.0, 50.0, 40.0);
    const Shape high = Plate(90.0, 0.0, 20.0, 50.0, 40.0);
    for (const JoinShape shape : {JoinShape::RightAngles, JoinShape::Slanted, JoinShape::EdgeToEdge}) {
        const auto join = SheetMetalEngine::JoinEdges(
            low, high, Edges(EdgeAt(low, {50.0, 20.0, kT}), EdgeAt(high, {90.0, 20.0, 20.0}), shape), SheetMetalRule{});
        ASSERT_TRUE(join.ok) << join.error;
        const FlatPattern flat = Flat(Joined(low, high, join.value));
        ASSERT_EQ(flat.bends.size(), 2U);
        const double angle = shape == JoinShape::RightAngles ? 90.0
                             : shape == JoinShape::Slanted   ? 45.0
                                                             : std::atan2(20.0, 40.0) * 180.0 / kPi;
        EXPECT_NEAR(flat.bends[0].angleDeg, angle, 1.0e-3);
        EXPECT_NEAR(flat.bends[1].angleDeg, angle, 1.0e-3);
    }
    const auto round = SheetMetalEngine::JoinEdges(
        low, high, Edges(EdgeAt(low, {50.0, 20.0, kT}), EdgeAt(high, {90.0, 20.0, 20.0}), JoinShape::FullRadius),
        SheetMetalRule{});
    EXPECT_FALSE(round.ok);
}

TEST(SheetMetalJoinTest, SheetsAboveEachOtherGetAUOrARoundBend) {
    const Shape low = Plate(0.0, 0.0, 0.0, 60.0, 40.0);
    for (const double length : {60.0, 45.0, 75.0}) {
        const Shape high = Plate(0.0, 0.0, 20.0, length, 40.0);
        const JoinSpec corners = Edges(EdgeAt(low, {60.0, 20.0, kT}), EdgeAt(high, {length, 20.0, 20.0 + kT}));
        const auto square = SheetMetalEngine::JoinEdges(low, high, corners, SheetMetalRule{});
        ASSERT_TRUE(square.ok) << square.error;
        EXPECT_EQ(Flat(Joined(low, high, square.value)).bends.size(), 2U);

        JoinSpec round = corners;
        round.shape = JoinShape::FullRadius;
        const auto half = SheetMetalEngine::JoinEdges(low, high, round, SheetMetalRule{});
        ASSERT_TRUE(half.ok) << half.error;
        const Shape sheet = Joined(low, high, half.value);
        const FlatPattern flat = Flat(sheet);
        ASSERT_EQ(flat.bends.size(), 1U);
        EXPECT_NEAR(flat.bends[0].radiusMm, 9.0, 1.0e-3);
        EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(sheet).value.max.x, std::max(60.0, length) + 11.0, 1.0e-3);
    }
}

TEST(SheetMetalJoinTest, TwoEdgesOfOneSheetCanBeJoined) {
    // A U whose legs are closed by a round bend would be a tube, so an open C is joined instead.
    const Shape low = Plate(0.0, 0.0, 0.0, 60.0, 40.0);
    const Shape high = Plate(0.0, 0.0, 20.0, 60.0, 40.0);
    const auto half = SheetMetalEngine::JoinEdges(
        low, high, Edges(EdgeAt(low, {60.0, 20.0, kT}), EdgeAt(high, {60.0, 20.0, 20.0})), SheetMetalRule{});
    ASSERT_TRUE(half.ok) << half.error;
    const Shape channel = Joined(low, high, half.value);
    const auto same = SheetMetalEngine::JoinEdges(
        channel, {}, Edges(EdgeAt(channel, {0.0, 20.0, kT}), EdgeAt(channel, {0.0, 20.0, 20.0}), JoinShape::FullRadius),
        SheetMetalRule{});
    ASSERT_TRUE(same.ok) << same.error;
    EXPECT_GT(Volume(same.value.added), 0.0);
}

TEST(SheetMetalJoinTest, JoinExplainsWhatIsWrong) {
    const Shape floor = Plate(0.0, 0.0, 0.0, 60.0, 40.0);
    const auto fails = [&](const Shape& other, const JoinSpec& spec, const char* reason) {
        const auto join = SheetMetalEngine::JoinEdges(floor, other, spec, SheetMetalRule{});
        EXPECT_FALSE(join.ok);
        EXPECT_NE(join.error.find(reason), std::string::npos) << join.error;
    };
    const int edge = EdgeAt(floor, {60.0, 20.0, kT});
    const Shape wall = Wall(70.0, 20.0, 30.0, 40.0);
    fails(wall, Edges(edge, EdgeAt(wall, {71.0, 0.0, 50.0})), "parallel");
    fails(wall, Edges(edge, -1), "Select an edge");
    const Shape side = Plate(80.0, 60.0, 0.0, 40.0, 40.0);
    fails(side, Edges(edge, EdgeAt(side, {80.0, 80.0, kT})), "beside each other");
    fails(side, Edges(edge, EdgeAt(side, {100.0, 60.0, kT})), "parallel");
    const Shape close = Plate(65.0, 0.0, 3.0, 40.0, 40.0);
    fails(close, Edges(edge, EdgeAt(close, {65.0, 20.0, 3.0})), "not enough room");
    const auto thick = KernelAdapter::MakeBox(40.0, 40.0, 3.0);
    const Shape thicker = spark3d::kernel::TranslateShape(thick.value, {80.0, 0.0, 20.0}).value;
    fails(thicker, Edges(edge, EdgeAt(thicker, {80.0, 20.0, 20.0})), "same thickness");
}

/// A plate of 100 by 60 mm with walls on two edges that meet at (100, 60).
Shape TwoWalls(CornerRelief relief, double size) {
    const Shape plate = Plate(0.0, 0.0, 0.0, 100.0, 60.0);
    EdgeFoldSpec spec;
    spec.edges = {EdgeAt(plate, {100.0, 30.0, kT}), EdgeAt(plate, {50.0, 60.0, kT})};
    spec.steps = {SheetMetalEngine::FlangeStep(25.0, 90.0, kR, kT).value};
    spec.cornerRelief = relief;
    spec.cornerSizeMm = size;
    const auto fold = SheetMetalEngine::FoldAtEdges(plate, spec, SheetMetalRule{});
    EXPECT_TRUE(fold.ok) << fold.error;
    if (!fold.ok) {
        return {};
    }
    const Shape rest = fold.value.removed.IsNull()
                           ? plate
                           : KernelAdapter::Boolean(plate, fold.value.removed, BooleanOp::Cut).value;
    return KernelAdapter::Boolean(rest, fold.value.added, BooleanOp::Fuse).value;
}

TEST(SheetMetalJoinTest, ACornerReliefOpensTheCornerWhereBendsMeet) {
    const double plain = Volume(TwoWalls(CornerRelief::None, 8.0));
    const Shape round = TwoWalls(CornerRelief::Round, 8.0);
    const Shape square = TwoWalls(CornerRelief::Square, 8.0);
    EXPECT_LT(Volume(round), plain - 1.0);
    EXPECT_LT(Volume(square), Volume(round));
    for (const Shape& sheet : {round, square}) {
        EXPECT_TRUE(KernelAdapter::Validate(sheet).isValid);
        EXPECT_EQ(Flat(sheet).bends.size(), 2U);
    }
}

TEST(SheetMetalJoinTest, ACutGoesAcrossTheBends) {
    const Shape plate = Plate(0.0, 0.0, 0.0, 100.0, 60.0);
    EdgeFoldSpec spec;
    spec.edges = {EdgeAt(plate, {100.0, 30.0, kT})};
    spec.steps = {SheetMetalEngine::FlangeStep(30.0, 90.0, kR, kT).value};
    const auto fold = SheetMetalEngine::FoldAtEdges(plate, spec, SheetMetalRule{});
    ASSERT_TRUE(fold.ok) << fold.error;
    Shape sheet = fold.value.removed.IsNull() ? plate : KernelAdapter::Boolean(plate, fold.value.removed, BooleanOp::Cut).value;
    sheet = KernelAdapter::Boolean(sheet, fold.value.added, BooleanOp::Fuse).value;

    UnfoldOptions options;
    options.kFactor = 0.5;
    for (const auto& face : KernelAdapter::EnumerateFaces(sheet)) {
        if (face.normal.z > 0.99 && face.area > 1000.0) {
            options.stationaryFace = face.index;
        }
    }
    // 20 mm wide, from the floor over the bend and 5 mm or more up the wall
    const Shape tool = spark3d::kernel::TranslateShape(KernelAdapter::MakeBox(30.0, 20.0, 40.0).value, {80.0, 20.0, -20.0}).value;
    const auto cut = SheetMetalEngine::CutAcrossBends(sheet, tool, options);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_NEAR(Volume(sheet) - Volume(cut.value.shape), 30.0 * 20.0 * kT, 0.05 * 1200.0);
    const auto box = KernelAdapter::ComputeBoundingBox(cut.value.shape).value;
    EXPECT_NEAR(box.max.z, KernelAdapter::ComputeBoundingBox(sheet).value.max.z, 1.0e-3);
    EXPECT_NEAR(Flat(sheet).areaMm2 - Flat(cut.value.shape).areaMm2, 600.0, 1.0);

    const Shape across = spark3d::kernel::TranslateShape(KernelAdapter::MakeBox(10.0, 80.0, 40.0).value, {50.0, -10.0, -20.0}).value;
    const auto pieces = SheetMetalEngine::CutAcrossBends(sheet, across, options);
    EXPECT_FALSE(pieces.ok);
    EXPECT_NE(pieces.error.find("several pieces"), std::string::npos) << pieces.error;
}

} // namespace
