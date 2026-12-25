// Finding the faults of imported surfaces, and repairing them.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/surface_heal.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

using namespace spark3d::kernel;

namespace {

Shape Must(const Result<Shape>& result) {
    EXPECT_TRUE(result.ok) << result.error;
    return result.value;
}
Healed Heal(const std::vector<Shape>& bodies, const HealSpec& spec) {
    auto result = HealSurfaces(bodies, spec);
    EXPECT_TRUE(result.ok) << result.error;
    return result.value;
}
int Count(const std::vector<Fault>& faults, FaultKind kind) {
    return static_cast<int>(std::ranges::count(faults, kind, &Fault::kind));
}
int FaceCount(const Shape& shape) {
    return static_cast<int>(KernelAdapter::EnumerateFaces(shape).size());
}
double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}
/// The sides of a cube of 10 mm as surfaces, each moved outwards by `apart`.
std::vector<Shape> LooseCube(double apart) {
    const Shape cube = Must(KernelAdapter::MakeBox(10, 10, 10));
    std::vector<Shape> sides;
    for (const auto& face : KernelAdapter::EnumerateFaces(cube)) {
        const Shape side = Must(KernelAdapter::GetFaceSubShape(cube, face.index));
        sides.push_back(Must(TranslateShape(side, {face.normal.x * apart, face.normal.y * apart, face.normal.z * apart})));
    }
    return sides;
}
/// A flat piece at the height `z` over the whole depth of the cube.
Shape Flat(double from, double to, double z) {
    const Plane3 ground{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
    const Shape line = Must(MakeLines({{SketchCurveKind::Line, {{from, 0}, {to, 0}}, 0.0}}, ground));
    return Must(ExtrudeLines(line, {0, 10, 0}));
}
/// The cube without its top.
std::vector<Shape> OpenCube(double apart = 0.0) {
    auto sides = LooseCube(apart);
    std::erase_if(sides, [](const Shape& side) { return KernelAdapter::ComputeBoundingBox(side).value.min.z > 9.0; });
    EXPECT_EQ(sides.size(), 5u);
    return sides;
}

} // namespace

TEST(SurfaceHealTest, ClosesSmallGapsToASolid) {
    const auto sides = LooseCube(0.02);
    const Healed healed = Heal(sides, {.gap = 0.1});
    EXPECT_EQ(Count(healed.before, FaultKind::OpenEdge), 24);
    EXPECT_TRUE(healed.left.empty());
    EXPECT_TRUE(healed.isSolid);
    EXPECT_NEAR(Volume(healed.shape), 1000.0, 15.0);
    EXPECT_GE(healed.closedGap, 0.02);
    EXPECT_LE(healed.closedGap, 0.1);
    EXPECT_EQ(FaceCount(healed.shape), 6);
}

TEST(SurfaceHealTest, LeavesWiderGapsOpen) {
    const Healed healed = Heal(LooseCube(0.02), {.gap = 0.005});
    EXPECT_FALSE(healed.isSolid);
    EXPECT_EQ(Count(healed.left, FaultKind::OpenEdge), 24);
}

TEST(SurfaceHealTest, NeedsNoGapWhereTheFacesMeet) {
    const Healed healed = Heal(LooseCube(0.0), {.gap = 1.0});
    EXPECT_TRUE(healed.isSolid);
    EXPECT_NEAR(Volume(healed.shape), 1000.0, 1.0e-6);
    EXPECT_LE(healed.closedGap, 0.001);
}

TEST(SurfaceHealTest, PatchesHolesUpToTheirSize) {
    const Healed open = Heal(OpenCube(), {});
    EXPECT_FALSE(open.isSolid);
    EXPECT_EQ(Count(open.left, FaultKind::OpenEdge), 4);
    EXPECT_EQ(open.patches, 0);

    const Healed tooLarge = Heal(OpenCube(), {.hole = 14.0}); // It is 14.14 mm across
    EXPECT_FALSE(tooLarge.isSolid);

    const Healed closed = Heal(OpenCube(), {.hole = 15.0});
    EXPECT_TRUE(closed.isSolid);
    EXPECT_EQ(closed.patches, 1);
    EXPECT_NEAR(Volume(closed.shape), 1000.0, 1.0e-6);
}

TEST(SurfaceHealTest, PatchesHolesWithUnevenBorders) {
    const Healed closed = Heal(OpenCube(0.02), {.gap = 0.1, .hole = 15.0});
    EXPECT_TRUE(closed.isSolid);
    EXPECT_EQ(closed.patches, 1);
    EXPECT_NEAR(Volume(closed.shape), 1000.0, 15.0);

    // The end of a tube that was cut by a bent face is not flat.
    const Shape tube = Must(ExtrudeLines(
        Must(MakeLines({{SketchCurveKind::Circle, {{0, 0}}, 5.0}}, {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}})), {0, 0, 40}));
    const Shape bent = Must(KernelAdapter::MakeCylinder(20, 40, {{0, -20, 45}, {0, 1, 0}}));
    const Healed ends = Heal({Must(TrimWith(tube, bent, false))}, {.hole = 12.0});
    EXPECT_TRUE(ends.isSolid);
    EXPECT_EQ(ends.patches, 2);
}

TEST(SurfaceHealTest, RemovesFacesWithoutWidth) {
    auto sides = OpenCube();
    sides.push_back(Flat(0, 5, 10));
    sides.push_back(Flat(5, 5.004, 10));
    sides.push_back(Flat(5.004, 10, 10));
    const auto faults = FindFaults(sides, 0.01);
    ASSERT_TRUE(faults.ok) << faults.error;
    EXPECT_EQ(Count(faults.value, FaultKind::Sliver), 1);
    EXPECT_EQ(Count(faults.value, FaultKind::SmallEdge), 2);
    for (const auto& fault : faults.value) {
        EXPECT_GE(fault.line.size(), 2u);
        if (fault.kind == FaultKind::Sliver) {
            EXPECT_EQ(fault.body, 6);
            EXPECT_EQ(fault.face, 0);
        }
    }

    const Healed healed = Heal(sides, {.gap = 0.05, .small = 0.01});
    EXPECT_TRUE(healed.isSolid);
    EXPECT_TRUE(healed.left.empty());
    EXPECT_EQ(FaceCount(healed.shape), 7);
    EXPECT_NEAR(Volume(healed.shape), 1000.0, 1.0);

    const Healed merged = Heal(sides, {.gap = 0.05, .small = 0.01, .mergeFaces = true});
    EXPECT_TRUE(merged.isSolid);
    EXPECT_EQ(FaceCount(merged.shape), 6);
}

TEST(SurfaceHealTest, FindsPartsThatTouchOnlyAlongALine) {
    const Shape one = Must(KernelAdapter::MakeBox(10, 10, 10));
    const auto touching = [&](Vec3 at, BooleanOp op = BooleanOp::Fuse) {
        const Shape both = Must(KernelAdapter::Boolean(one, Must(KernelAdapter::MakeBox(10, 10, 10, at)), op));
        const auto faults = FindFaults({both}, 0.01);
        EXPECT_TRUE(faults.ok) << faults.error;
        return Count(faults.value, FaultKind::LineTouch);
    };
    EXPECT_EQ(touching({10, 10, 0}), 1);
    EXPECT_EQ(touching({10, 10, 4}), 1);
    EXPECT_EQ(touching({10, 5, 0}), 0) << "a wall between them";
    EXPECT_EQ(touching({9, 9, 0}), 0);
    EXPECT_EQ(touching({30, 0, 0}), 0);
}

TEST(SurfaceHealTest, FindsWallsWithoutThickness) {
    const Shape plate = Must(KernelAdapter::MakeBox(40, 40, 10));
    const auto drilled = [&](std::vector<Vec3> holes, double radius) {
        Shape part = plate;
        for (const Vec3& at : holes) {
            part = Must(KernelAdapter::Boolean(part, Must(KernelAdapter::MakeCylinder(radius, 30, {{at.x, at.y, -10}, {0, 0, 1}})), BooleanOp::Cut));
        }
        const auto faults = FindFaults({part}, 0.01);
        EXPECT_TRUE(faults.ok) << faults.error;
        return Count(faults.value, FaultKind::EmptyWall) + Count(faults.value, FaultKind::LineTouch);
    };
    EXPECT_GE(drilled({{5, 20, 0}}, 5), 1) << "the hole just reaches the side";
    EXPECT_GE(drilled({{15, 20, 0}, {25, 20, 0}}, 5), 1) << "two holes just reach each other";
    EXPECT_EQ(drilled({{5.5, 20, 0}}, 5), 0);
    EXPECT_EQ(drilled({{4, 20, 0}}, 5), 0) << "open at the side";
    EXPECT_EQ(drilled({{12, 20, 0}, {28, 20, 0}}, 5), 0);
}

TEST(SurfaceHealTest, KeepsSoundBodies) {
    const Shape can = Must(KernelAdapter::MakeCylinder(5, 20));
    const auto faults = FindFaults({can}, 0.01);
    ASSERT_TRUE(faults.ok) << faults.error;
    EXPECT_TRUE(faults.value.empty());
    const Healed healed = Heal({can}, {});
    EXPECT_TRUE(healed.isSolid);
    EXPECT_NEAR(Volume(healed.shape), Volume(can), 1.0e-6);
    // The body itself is not touched.
    EXPECT_EQ(FaceCount(can), 3);
}

TEST(SurfaceHealTest, RefusesWhatItCannotUse) {
    EXPECT_FALSE(HealSurfaces({}, {}).ok);
    EXPECT_FALSE(HealSurfaces(LooseCube(0.0), {.gap = 0.0}).ok);
}
