// Checks over a whole assembly, and the way out for one of its parts.
#include "spark3d/kernel/bonded_area.hpp"
#include "spark3d/assembly/clearance.hpp"
#include "spark3d/assembly/removal_path.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::assembly;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;

Shape Box(Vec3 at, Vec3 size) {
    return kernel::TranslateShape(KernelAdapter::MakeBox(size.x, size.y, size.z).value, at).value;
}

Shape Cut(const Shape& from, const Shape& tool) {
    const auto cut = KernelAdapter::Boolean(from, tool, kernel::BooleanOp::Cut);
    EXPECT_TRUE(cut) << cut.error;
    return cut.value;
}

Shape Joined(const Shape& a, const Shape& b) { return KernelAdapter::Boolean(a, b, kernel::BooleanOp::Fuse).value; }

std::shared_ptr<const ContactSurface> SurfaceOf(const Shape& shape) {
    const auto made = ContactSurface::Make(shape);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

TEST(ClearanceTest, SortsPairsByWhatIsWrong) {
    const std::vector<CheckedPart> parts{{"base", Box({0, 0, 0}, {50, 50, 10})},
                                         {"on top", Box({0, 0, 10}, {10, 10, 10})},
                                         {"too deep", Box({20, 0, 8}, {10, 10, 10})},
                                         {"above", Box({40, 0, 10.4}, {10, 10, 10})},
                                         {"far", Box({0, 40, 30}, {10, 10, 10})}};
    ClearanceOptions options;
    auto report = CheckClearances(parts, options);
    ASSERT_EQ(report.pairs.size(), 1U);
    EXPECT_EQ(report.pairs[0].b, "too deep");
    EXPECT_EQ(report.pairs[0].state, PairState::Overlap);
    EXPECT_NEAR(report.pairs[0].volume, 200.0, 1e-6);
    EXPECT_FALSE(report.pairs[0].overlap.IsNull());

    options.least = 0.5;
    options.withTouching = true;
    report = CheckClearances(parts, options);
    ASSERT_EQ(report.pairs.size(), 3U);
    EXPECT_EQ(report.pairs[1].b, "above");
    EXPECT_EQ(report.pairs[1].state, PairState::TooClose);
    EXPECT_NEAR(report.pairs[1].distance, 0.4, 1e-9);
    EXPECT_NEAR(report.pairs[1].atB.z, 10.4, 1e-9);
    EXPECT_EQ(report.pairs[2].b, "on top");
    EXPECT_EQ(report.pairs[2].state, PairState::Touch);

    options.ignored = {PairKey("too deep", "base")};
    EXPECT_EQ(CheckClearances(parts, options).pairs.size(), 2U);
    EXPECT_TRUE(CheckClearances(parts, options, [](double) { return false; }).wasStopped);
}

TEST(ClearanceTest, FindsAPartInsideOfAnotherOne) {
    const auto report = CheckClearances({{"a", Box({0, 0, 0}, {50, 50, 50})}, {"b", Box({20, 20, 20}, {5, 5, 5})}}, {});
    ASSERT_EQ(report.pairs.size(), 1U);
    EXPECT_NEAR(report.pairs[0].volume, 125.0, 1e-6);
}

TEST(ClearanceTest, AShaftInItsHoleTouches) {
    const auto shaft = KernelAdapter::MakeCylinder(8, 60).value;
    const auto block = Cut(Box({-20, -20, 0}, {40, 40, 20}), shaft);
    ClearanceOptions options;
    EXPECT_TRUE(CheckClearances({{"block", block}, {"shaft", shaft}}, options).pairs.empty());
    options.withTouching = true;
    ASSERT_EQ(CheckClearances({{"block", block}, {"shaft", shaft}}, options).pairs.size(), 1U);
    const auto thin = KernelAdapter::MakeCylinder(7.8, 60).value;
    options.least = 0.25;
    const auto report = CheckClearances({{"block", block}, {"shaft", thin}}, options);
    ASSERT_EQ(report.pairs.size(), 1U);
    EXPECT_NEAR(report.pairs[0].distance, 0.2, 1e-6);
    options.least = 0.15;
    EXPECT_TRUE(CheckClearances({{"block", block}, {"shaft", thin}}, options).pairs.empty());
}

TEST(ClearanceTest, AGapIsMeasuredWhereThePartsAreNow) {
    const auto a = SurfaceOf(Box({0, 0, 0}, {10, 10, 10}));
    kernel::Plane3 place;
    place.origin = {13, 14, 0}; // 3 mm and 4 mm from the edge
    const auto gap = FindGap(*a, {}, *a, place, 10);
    ASSERT_TRUE(gap);
    EXPECT_NEAR(gap->distance, 5.0, 1e-9);
    EXPECT_NEAR(gap->atA.x, 10.0, 1e-9);
    EXPECT_NEAR(gap->atB.y, 14.0, 1e-9);
    EXPECT_FALSE(FindGap(*a, {}, *a, place, 4.9));
}

/// The part must not run into anything on its way, looked at more closely than the search does.
void ExpectFree(const RemovalPath& path, const std::vector<std::shared_ptr<const ContactSurface>>& moving,
                const std::vector<std::shared_ptr<const ContactSurface>>& others) {
    for (double at = 0.0; at <= path.Length(); at += 0.3) {
        const auto motion = path.MotionAt(at);
        for (const auto& part : moving) {
            for (const auto& other : others) {
                ASSERT_FALSE(FindOverlap(*part, motion, *other, {})) << "at " << at << " of " << path.Length();
            }
        }
    }
}

TEST(RemovalPathTest, AShaftLeavesItsHoleStraight) {
    const auto shaft = kernel::TranslateShape(KernelAdapter::MakeCylinder(8, 30).value, {0, 0, -10}).value;
    // Closed below
    const auto block = SurfaceOf(Joined(Cut(Box({-20, -20, -10}, {40, 40, 30}), shaft), Box({-20, -20, -20}, {40, 40, 10})));
    const auto part = SurfaceOf(shaft);
    const auto path = FindRemovalPath({part}, {block});
    ASSERT_TRUE(path) << path.error;
    ASSERT_EQ(path.value.places.size(), 2U);
    EXPECT_GT(path.value.places[1].origin.z, 25.0);
    EXPECT_NEAR(path.value.places[1].origin.x, 0.0, 1e-6);
    ExpectFree(path.value, {part}, {block});
}

TEST(RemovalPathTest, GoesAroundACorner) {
    // A box with a lid that is open on one side only: up, and then out to the side
    const auto inside = Box({5, 5, 5}, {50, 30, 50});
    auto housing = Cut(Box({0, 0, 0}, {60, 40, 60}), inside);
    housing = Cut(housing, Box({50, 5, 35}, {20, 30, 20}));
    const auto part = SurfaceOf(Box({20, 12, 5}, {14, 14, 14}));
    const auto other = SurfaceOf(housing);
    const auto path = FindRemovalPath({part}, {other});
    ASSERT_TRUE(path) << path.error;
    EXPECT_GE(path.value.places.size(), 3U);
    EXPECT_GT(path.value.places.back().origin.x, 30.0);
    ExpectFree(path.value, {part}, {other});
    // The same search finds the same way.
    EXPECT_EQ(FindRemovalPath({part}, {other}).value.places.size(), path.value.places.size());
}

TEST(RemovalPathTest, TurnsALongPartWhenItMust) {
    // The bar lies along X. The window in the lid is long along Y.
    auto housing = Cut(Box({-30, -30, 0}, {60, 60, 40}), Box({-27, -27, 3}, {54, 54, 34}));
    housing = Cut(housing, Box({-6, -26, 30}, {12, 52, 20}));
    const auto bar = SurfaceOf(Box({-20, -3, 10}, {40, 6, 6}));
    const auto other = SurfaceOf(housing);
    const auto path = FindRemovalPath({bar}, {other});
    ASSERT_TRUE(path) << path.error;
    ExpectFree(path.value, {bar}, {other});
    RemovalOptions straight;
    straight.mayTurn = false;
    straight.mostTries = 150;
    EXPECT_FALSE(FindRemovalPath({bar}, {other}, straight));
}

TEST(RemovalPathTest, SaysWhatIsInTheWay) {
    const auto ball = SurfaceOf(Box({10, 10, 10}, {5, 5, 5}));
    const auto closed = SurfaceOf(Cut(Box({0, 0, 0}, {30, 30, 30}), Box({5, 5, 5}, {20, 20, 20})));
    RemovalOptions options;
    options.mostTries = 60;
    EXPECT_FALSE(FindRemovalPath({ball}, {closed}, options));
    EXPECT_FALSE(FindRemovalPath({}, {closed}));
    // A part that is stuck in another one from the start leaves that one out.
    const auto path = FindRemovalPath({ball}, {SurfaceOf(Box({12, 12, 12}, {10, 10, 10}))});
    ASSERT_TRUE(path) << path.error;
    EXPECT_EQ(path.value.leftOut, std::vector<std::size_t>{0});
}

TEST(GlueJointTest, MeasuresWhereThePartsMeet) {
    using kernel::KernelAdapter;
    const auto plate = KernelAdapter::MakeBox(100, 40, 5, {0, 0, 0}).value;
    const auto other = KernelAdapter::MakeBox(100, 40, 5, {75, 10, 5.2}).value;
    int top = -1;
    for (const auto& face : KernelAdapter::EnumerateFaces(plate)) {
        top = face.normal.z > 0.9 ? face.index : top;
    }
    const auto flat = kernel::FindBondedArea(plate, {top}, other, 0.3);
    ASSERT_TRUE(flat) << flat.error;
    EXPECT_NEAR(flat.value.area, 25 * 30, 1e-6);
    EXPECT_NEAR(flat.value.gap, 0.2, 1e-6);
    EXPECT_EQ(kernel::FindBondedArea(plate, {top}, other, 0.1).value.area, 0.0);

    // A pin of 30 in a hole that is 20 deep
    const auto pin = KernelAdapter::MakeCylinder(5, 30, {{0, 0, 0}, {0, 0, 1}}).value;
    const auto bore = KernelAdapter::MakeCylinder(5.1, 20, {{0, 0, 0}, {0, 0, 1}}).value;
    const auto block = KernelAdapter::Boolean(KernelAdapter::MakeBox(20, 20, 20, {-10, -10, 0}).value, bore, kernel::BooleanOp::Cut).value;
    int side = -1;
    for (const auto& face : KernelAdapter::EnumerateFaces(pin)) {
        side = face.surfaceType == kernel::FaceSurfaceType::Cylinder ? face.index : side;
    }
    const auto round = kernel::FindBondedArea(pin, {side}, block, 0.2);
    ASSERT_TRUE(round) << round.error;
    EXPECT_NEAR(round.value.area, 2 * 3.14159265 * 5 * 20, 15);
    EXPECT_NEAR(round.value.gap, 0.1, 0.03);
}

} // namespace
