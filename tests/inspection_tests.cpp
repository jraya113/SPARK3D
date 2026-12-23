#include "spark3d/inspection/surface_checks.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <numbers>

namespace {

using namespace spark3d;
using namespace spark3d::inspection;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;

Surface MeshOf(const Shape& shape) {
    const auto mesh = io::IoPipeline::TessellateShape(shape, 0.05);
    EXPECT_TRUE(mesh) << mesh.error;
    return {mesh.value.positions, mesh.value.triangles};
}
Shape Cut(const Shape& a, const Shape& b) {
    const auto cut = KernelAdapter::Boolean(a, b, BooleanOp::Cut);
    EXPECT_TRUE(cut) << cut.error;
    return cut.value;
}
Shape Box(double x, double y, double z, kernel::Vec3 at = {}) {
    return KernelAdapter::MakeBox(x, y, z, at).value;
}

TEST(DraftCheckTest, StraightWallsNeedDraft) {
    const auto check = CheckDraft(MeshOf(Box(40, 30, 20)), {0, 0, 5}, 1.0);
    ASSERT_TRUE(check) << check.error;
    EXPECT_NEAR(check.value.Area(Release::Cavity), 1200.0, 1.0);
    EXPECT_NEAR(check.value.Area(Release::Core), 1200.0, 1.0);
    EXPECT_NEAR(check.value.Area(Release::Shallow), 2800.0, 2.0);
    EXPECT_DOUBLE_EQ(check.value.Area(Release::Undercut), 0.0);
    EXPECT_GT(check.value.surface.triangles.size(), 1000U); // Fine enough to show where it changes

    // Without a wanted angle the walls are fine.
    const auto any = CheckDraft(MeshOf(Box(40, 30, 20)), {0, 0, 1}, 0.0);
    EXPECT_DOUBLE_EQ(any.value.Area(Release::Shallow), 0.0);
}

TEST(DraftCheckTest, ConeHasTheDraftOfItsAngle) {
    // 5 mm in 50 mm is 5.7 degrees.
    const auto cone = KernelAdapter::MakeCone(25.0, 20.0, 50.0);
    ASSERT_TRUE(cone) << cone.error;
    const auto mesh = MeshOf(cone.value);
    EXPECT_DOUBLE_EQ(CheckDraft(mesh, {0, 0, 1}, 5.0).value.Area(Release::Shallow), 0.0);
    EXPECT_GT(CheckDraft(mesh, {0, 0, 1}, 6.0).value.Area(Release::Shallow), 6000.0);
}

TEST(DraftCheckTest, HoleInTheSideIsAnUndercut) {
    const auto drill = KernelAdapter::MakeCylinder(5.0, 100.0, {{-10, 15, 10}, {1, 0, 0}});
    ASSERT_TRUE(drill) << drill.error;
    const auto mesh = MeshOf(Cut(Box(40, 30, 20), drill.value));
    const auto check = CheckDraft(mesh, {0, 0, 1}, 0.0);
    ASSERT_TRUE(check) << check.error;
    const double wall = 2.0 * std::numbers::pi * 5.0 * 40.0;
    EXPECT_NEAR(check.value.Area(Release::Undercut), wall, 0.02 * wall);
    // Along the hole there is no undercut.
    EXPECT_NEAR(CheckDraft(mesh, {1, 0, 0}, 0.0).value.Area(Release::Undercut), 0.0, 1.0);
}

TEST(DraftCheckTest, RibUnderALidIsFoundWhereTheLidCoversIt) {
    // An I shape on its side: the web's walls lie between the flanges.
    const auto part = Cut(Cut(Box(40, 30, 30), Box(15, 30, 20, {0, 0, 5})), Box(15, 30, 20, {25, 0, 5}));
    const auto check = CheckDraft(MeshOf(part), {0, 0, 1}, 0.0);
    // The two walls of the web and the inner sides of the flanges.
    EXPECT_NEAR(check.value.Area(Release::Undercut), 2 * 600.0 + 4 * 450.0, 30.0);
}

TEST(DraftCheckTest, NeedsADirectionAndASurface) {
    EXPECT_FALSE(CheckDraft(MeshOf(Box(1, 1, 1)), {0, 0, 0}, 1.0));
    EXPECT_FALSE(CheckDraft({}, {0, 0, 1}, 1.0));
}

TEST(ThicknessCheckTest, OpenBoxShowsItsWalls) {
    const auto part = Cut(Box(60, 40, 30), Box(54, 34, 28, {3, 3, 2}));
    const auto check = CheckThickness(MeshOf(part));
    ASSERT_TRUE(check) << check.error;
    EXPECT_NEAR(check.value.least, 2.0, 1.0e-3);
    EXPECT_NEAR(check.value.most, 60.0, 0.1); // Along the floor
    EXPECT_NEAR(check.value.ShareBelow(1.9), 0.0, 1.0e-9);
    EXPECT_GT(check.value.ShareBelow(2.5), 0.2);
    EXPECT_LT(check.value.ShareBelow(2.5), 0.4);
    EXPECT_NEAR(check.value.ShareBelow(3.5) + check.value.ShareAbove(3.5), 1.0, 1.0e-9);
}

TEST(ThicknessCheckTest, TubeAndBall) {
    const auto ball = KernelAdapter::MakeSphere(10.0);
    ASSERT_TRUE(ball) << ball.error;
    const auto check = CheckThickness(MeshOf(ball.value));
    ASSERT_TRUE(check) << check.error;
    EXPECT_NEAR(check.value.least, 20.0, 0.3);
    EXPECT_FALSE(CheckThickness({}));
}

TEST(OverhangTest, ATableNeedsSupportUnderItsTop) {
    // A post of 10 x 10 x 20 with a top of 30 x 30 x 5
    const auto table = KernelAdapter::Boolean(Box(10, 10, 20), Box(30, 30, 5, {-10, -10, 20}), BooleanOp::Fuse);
    ASSERT_TRUE(table) << table.error;
    const auto mesh = MeshOf(table.value);
    const auto check = CheckOverhang(mesh, {0, 0, 2}, 45.0);
    ASSERT_TRUE(check) << check.error;
    EXPECT_NEAR(check.value.Area(Printing::Bed), 100.0, 0.5);
    EXPECT_NEAR(check.value.Area(Printing::Overhang), 800.0, 2.0);
    EXPECT_NEAR(check.value.support, 16000.0, 300.0);
    EXPECT_NEAR(check.value.height, 25.0, 1.0e-6);
    // On its head it needs none, and that is what the ranking finds.
    const auto turned = CheckOverhang(mesh, {0, 0, -1}, 45.0);
    EXPECT_NEAR(turned.value.Area(Printing::Bed), 900.0, 1.0);
    EXPECT_NEAR(turned.value.Area(Printing::Overhang), 0.0, 0.5);
    EXPECT_NEAR(turned.value.support, 0.0, 1.0);
    const auto places = RankPrintPlaces(mesh, 45.0);
    ASSERT_GE(places.size(), 2U);
    EXPECT_NEAR(places.front().up.z, -1.0, 1.0e-6);
    EXPECT_NEAR(places.front().support, 0.0, 1.0);
    EXPECT_NEAR(places.front().bed, 900.0, 1.0);
}

TEST(OverhangTest, TheAngleDecides) {
    // The wall leans over by 26.6 degrees from upright.
    const auto cone = KernelAdapter::MakeCone(10.0, 20.0, 20.0);
    ASSERT_TRUE(cone) << cone.error;
    const auto mesh = MeshOf(cone.value);
    EXPECT_NEAR(CheckOverhang(mesh, {0, 0, 1}, 45.0).value.Area(Printing::Overhang), 0.0, 1.0);
    EXPECT_GT(CheckOverhang(mesh, {0, 0, 1}, 20.0).value.Area(Printing::Overhang), 1500.0);
    EXPECT_FALSE(CheckOverhang(mesh, {0, 0, 0}, 45.0));
    EXPECT_FALSE(CheckOverhang({}, {0, 0, 1}, 45.0));
}

} // namespace
