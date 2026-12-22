#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mold_split.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::kernel;
constexpr double kPi = std::numbers::pi;

Shape Made(const Result<Shape>& shape) {
    EXPECT_TRUE(shape) << shape.error;
    return shape.value;
}
Shape Box(double dx, double dy, double dz, const Vec3& origin = {}) {
    return Made(KernelAdapter::MakeBox(dx, dy, dz, origin));
}
Shape Cylinder(double radius, double height, const Axis3& axis) {
    return Made(KernelAdapter::MakeCylinder(radius, height, axis));
}
Shape Cut(const Shape& from, const Shape& tool) {
    return Made(KernelAdapter::Boolean(from, tool, BooleanOp::Cut));
}
Shape Fuse(const Shape& a, const Shape& b) {
    return Made(KernelAdapter::Boolean(a, b, BooleanOp::Fuse));
}
double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    EXPECT_TRUE(volume) << volume.error;
    return volume.value;
}
bool Overlap(const Shape& a, const Shape& b) {
    const auto overlap = KernelAdapter::SolidsOverlap(a, b);
    EXPECT_TRUE(overlap) << overlap.error;
    return !overlap || overlap.value;
}
Vec3 Scaled(const Vec3& v, double factor) {
    return {v.x * factor, v.y * factor, v.z * factor};
}
Vec3 Unit(const Vec3& v) {
    return Scaled(v, 1.0 / std::hypot(v.x, v.y, v.z));
}

/// A 40 x 30 x 20 box that is open at the bottom, with walls and a ceiling of 3.
Shape Cup() {
    return Cut(Box(40, 30, 20), Box(34, 24, 17, {3, 3, 0}));
}
Shape WithFillets(const Shape& solid, double radius, bool topOnly) {
    std::vector<int> edges;
    for (const auto& edge : KernelAdapter::EnumerateEdges(solid)) {
        if (!topOnly || (edge.start.z > 19.0 && edge.end.z > 19.0)) {
            edges.push_back(edge.index);
        }
    }
    return Made(KernelAdapter::FilletEdges(solid, edges, radius));
}

/// The shape turned so that `pull` points along +z and the mold block lies square to the axes.
Shape InPullFrame(const Shape& shape, const Vec3& pull) {
    const Vec3 p = Unit(pull);
    if (std::hypot(p.x, p.y) < 1.0e-9) {
        return p.z > 0.0 ? shape : Made(RotateShape(shape, {{}, {1, 0, 0}}, 180.0));
    }
    const double turn = std::atan2(p.x, -p.y); // Brings the level direction across the pull onto x
    const Shape level = Made(RotateShape(shape, {{}, {0, 0, 1}}, -turn * 180.0 / kPi));
    const double side = -p.x * std::sin(turn) + p.y * std::cos(turn);
    return Made(RotateShape(level, {{}, {1, 0, 0}}, std::atan2(side, p.z) * 180.0 / kPi));
}

struct Mold {
    MoldHalves halves;
    double cavity = 0.0; // Volumes
    double core = 0.0;
    BoundingBox block{}; // In the frame of the pull
};

/// Splits and checks all that must hold for every mold: two sound solids that fill the block
/// around the part without sharing space, and that open without running into the part.
/// `tolerance` is relative to the block. The volume of twisted parting faces is only measured to about 1e-4.
Mold Split(const Shape& part, const MoldSpec& spec, double tolerance = 1.0e-9) {
    Mold mold;
    const auto result = SplitMold(part, spec);
    EXPECT_TRUE(result) << result.error;
    if (!result) {
        return mold;
    }
    mold.halves = result.value;
    const Shape& cavity = mold.halves.cavity;
    const Shape& core = mold.halves.core;
    for (const Shape& half : {cavity, core}) {
        const auto report = KernelAdapter::Validate(half);
        EXPECT_TRUE(report.isValid) << report.message;
        EXPECT_EQ(report.solidCount, 1);
    }
    const Shape scaled = Made(ScaleShape(part, {}, 1.0 + spec.shrinkage / 100.0));
    const auto bounds = KernelAdapter::ComputeBoundingBox(InPullFrame(Made(MakeCompound({cavity, core})), spec.pull));
    EXPECT_TRUE(bounds) << bounds.error;
    mold.block = bounds.value;
    mold.cavity = VolumeOf(cavity);
    mold.core = VolumeOf(core);
    const double blockVolume = mold.block.SizeX() * mold.block.SizeY() * mold.block.SizeZ();
    EXPECT_NEAR(mold.cavity + mold.core + VolumeOf(scaled), blockVolume, std::max(tolerance, 1.0e-5) * blockVolume);

    // The cavity is the half on the side of the pull.
    const auto top = KernelAdapter::ComputeBoundingBox(InPullFrame(cavity, spec.pull));
    const auto bottom = KernelAdapter::ComputeBoundingBox(InPullFrame(core, spec.pull));
    EXPECT_NEAR(top.value.max.z, mold.block.max.z, 1.0e-3);
    EXPECT_NEAR(bottom.value.min.z, mold.block.min.z, 1.0e-3);
    EXPECT_GT(top.value.min.z, mold.block.min.z + 1.0);
    EXPECT_LT(bottom.value.max.z, mold.block.max.z - 1.0);

    EXPECT_FALSE(Overlap(cavity, core));
    EXPECT_FALSE(Overlap(cavity, scaled));
    EXPECT_FALSE(Overlap(core, scaled));
    for (const double way : {0.5, 12.0}) {
        EXPECT_FALSE(Overlap(Made(TranslateShape(cavity, Scaled(Unit(spec.pull), way))), scaled)) << way;
        EXPECT_FALSE(Overlap(Made(TranslateShape(core, Scaled(Unit(spec.pull), -way))), scaled)) << way;
    }

    EXPECT_FALSE(mold.halves.partingLines.empty());
    for (const auto& line : mold.halves.partingLines) {
        EXPECT_GE(line.size(), 4U);
        if (!line.empty()) {
            EXPECT_NEAR(line.front().x, line.back().x, 1.0e-9);
            EXPECT_NEAR(line.front().y, line.back().y, 1.0e-9);
            EXPECT_NEAR(line.front().z, line.back().z, 1.0e-9);
        }
    }
    return mold;
}

/// The lowest and highest height of a parting line along `pull`.
std::pair<double, double> HeightRange(const std::vector<Vec3>& line, const Vec3& pull = {0, 0, 1}) {
    const Vec3 p = Unit(pull);
    double low = 1.0e300;
    double high = -1.0e300;
    for (const Vec3& point : line) {
        const double height = point.x * p.x + point.y * p.y + point.z * p.z;
        low = std::min(low, height);
        high = std::max(high, height);
    }
    return {low, high};
}

void ExpectFailure(const Shape& part, const MoldSpec& spec, const std::string& word) {
    const auto result = SplitMold(part, spec);
    ASSERT_FALSE(result);
    EXPECT_NE(result.error.find(word), std::string::npos) << result.error;
    // The reason is for users, not for programmers.
    for (const char* jargon : {"BRep", "OCC", "Standard_", "TopoDS", "shell", "wire"}) {
        EXPECT_EQ(result.error.find(jargon), std::string::npos) << result.error;
    }
}

TEST(MoldSplitTest, BoxPartsAtItsBottom) {
    const Mold mold = Split(Box(40, 30, 20), {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 0.0, 1.0e-9);
    EXPECT_NEAR(high, 0.0, 1.0e-9);
    EXPECT_NEAR(mold.block.SizeX(), 100.0, 1.0e-3);
    EXPECT_NEAR(mold.block.SizeY(), 90.0, 1.0e-3);
    EXPECT_NEAR(mold.block.SizeZ(), 80.0, 1.0e-3);
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0, 1.0e-6);
    EXPECT_NEAR(mold.cavity, 100.0 * 90.0 * 50.0 - 24000.0, 1.0e-6);
}

TEST(MoldSplitTest, StraightWallsCanGoToTheCore) {
    MoldSpec spec;
    spec.wallsToCore = true;
    const Mold mold = Split(Box(40, 30, 20), spec);
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[0]).first, 20.0, 1.0e-9);
    EXPECT_NEAR(mold.cavity, 100.0 * 90.0 * 30.0, 1.0e-6);
}

TEST(MoldSplitTest, MarginsGiveTheSizeOfTheBlock) {
    MoldSpec spec;
    spec.pull = {0, 0, -2};
    spec.sideMargin = 5.0;
    spec.cavityMargin = 10.0;
    spec.coreMargin = 20.0;
    const Mold mold = Split(Box(40, 30, 20), spec);
    EXPECT_NEAR(mold.block.SizeX(), 50.0, 1.0e-3);
    EXPECT_NEAR(mold.block.SizeY(), 40.0, 1.0e-3);
    EXPECT_NEAR(mold.block.SizeZ(), 50.0, 1.0e-3);
    // The cavity opens downwards here, so it lies below the part.
    const auto cavity = KernelAdapter::ComputeBoundingBox(mold.halves.cavity);
    ASSERT_TRUE(cavity) << cavity.error;
    EXPECT_NEAR(cavity.value.min.z, -10.0, 1.0e-3);
    EXPECT_NEAR(mold.core, 50.0 * 40.0 * 20.0, 1.0e-6);
}

TEST(MoldSplitTest, TaperedBoxPartsAtItsWideEnd) {
    DraftSpec draft;
    draft.faceIndices = {0, 1, 2, 3};
    draft.angleDegrees = 5.0;
    const auto tapered = KernelAdapter::ApplyDraft(Box(40, 30, 20), draft);
    ASSERT_TRUE(tapered) << tapered.error;
    ASSERT_LT(VolumeOf(tapered.value), 24000.0 - 100.0);
    const Mold mold = Split(tapered.value, {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[0]).second, 0.0, 1.0e-9);
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0, 1.0e-6);
}

TEST(MoldSplitTest, ThroughHoleIsShutOff) {
    const Shape part = Cut(Box(40, 30, 20), Cylinder(5, 40, {{20, 15, -10}, {0, 0, 1}}));
    const Mold mold = Split(part, {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 2U);
    // The first line is the outer one.
    EXPECT_GT(mold.halves.partingLines[0].size(), 4U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[1]).second, 0.0, 1.0e-9);
    // The pin that forms the hole hangs from the cavity and ends flush with the core.
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0, 1.0e-6);
    EXPECT_NEAR(mold.cavity, 100.0 * 90.0 * 50.0 - 24000.0 + kPi * 25.0 * 20.0, 1.0e-6);
}

TEST(MoldSplitTest, CupGetsAPlugOnTheCore) {
    const Mold mold = Split(Cup(), {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[0]).second, 0.0, 1.0e-9);
    // The inside walls belong to the core although the outside walls go to the cavity.
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0 + 34.0 * 24.0 * 17.0, 1.0e-6);
    EXPECT_NEAR(mold.cavity, 100.0 * 90.0 * 50.0 - 24000.0, 1.0e-6);
}

TEST(MoldSplitTest, HoleInTheCeilingOfACupIsShutOff) {
    const Shape part = Cut(Cup(), Cylinder(4, 40, {{20, 15, -10}, {0, 0, 1}}));
    const Mold mold = Split(part, {});
    ASSERT_EQ(mold.halves.partingLines.size(), 2U);
    // The halves meet on the underside of the ceiling.
    const auto [low, high] = HeightRange(mold.halves.partingLines[1]);
    EXPECT_NEAR(low, 17.0, 1.0e-9);
    EXPECT_NEAR(high, 17.0, 1.0e-9);
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0 + 34.0 * 24.0 * 17.0, 1.0e-6);
    EXPECT_NEAR(mold.cavity, 100.0 * 90.0 * 50.0 - 24000.0 + kPi * 16.0 * 3.0, 1.0e-6);

    MoldSpec spec;
    spec.wallsToCore = true;
    const Mold other = Split(part, spec);
    ASSERT_EQ(other.halves.partingLines.size(), 2U);
    EXPECT_NEAR(HeightRange(other.halves.partingLines[1]).first, 20.0, 1.0e-9);
    EXPECT_NEAR(other.cavity, 100.0 * 90.0 * 30.0, 1.0e-6);
}

TEST(MoldSplitTest, SphereIsDividedAtItsEquator) {
    const Mold mold = Split(Made(KernelAdapter::MakeSphere(15, {5, 5, 5})), {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 5.0, 1.0e-6);
    EXPECT_NEAR(high, 5.0, 1.0e-6);
    for (const Vec3& point : mold.halves.partingLines[0]) {
        EXPECT_NEAR(std::hypot(point.x - 5.0, point.y - 5.0), 15.0, 1.0e-6);
    }
    EXPECT_NEAR(mold.cavity, mold.core, 1.0e-3);
}

TEST(MoldSplitTest, SphereWithSlantedPull) {
    MoldSpec spec;
    spec.pull = {1, 2, 3};
    const Mold mold = Split(Made(KernelAdapter::MakeSphere(15, {5, 5, 5})), spec);
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0], spec.pull);
    const double center = (5.0 + 10.0 + 15.0) / std::sqrt(14.0);
    EXPECT_NEAR(low, center, 1.0e-4);
    EXPECT_NEAR(high, center, 1.0e-4);
    EXPECT_NEAR(mold.cavity, mold.core, 1.0);
}

TEST(MoldSplitTest, CylinderOnItsSide) {
    const Mold mold = Split(Cylinder(10, 50, {{0, 0, 3}, {1, 0, 0}}), {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    // Straight through the axis: along both sides and across the two flat ends.
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 3.0, 1.0e-9);
    EXPECT_NEAR(high, 3.0, 1.0e-9);
    EXPECT_EQ(mold.halves.partingLines[0].size(), 5U);
    EXPECT_NEAR(mold.cavity, mold.core, 1.0e-3);
    EXPECT_NEAR(mold.cavity, 110.0 * 80.0 * 40.0 - 0.5 * kPi * 100.0 * 50.0, 1.0e-3);

    // The same with the other half forming the walls: no wall is left whole to choose for.
    MoldSpec spec;
    spec.wallsToCore = true;
    const Mold other = Split(Cylinder(10, 50, {{0, 0, 3}, {1, 0, 0}}), spec);
    EXPECT_TRUE(other.halves.flat);
    EXPECT_NEAR(other.cavity, other.core, 1.0e-3);

    // Upright it is a plain flat split.
    const Mold upright = Split(Cylinder(10, 50, {{0, 0, 0}, {0, 0, 1}}), {});
    EXPECT_TRUE(upright.halves.flat);
}

TEST(MoldSplitTest, ConeOnItsSide) {
    const Mold mold = Split(Made(KernelAdapter::MakeCone(10, 4, 30, {{0, 0, 0}, {1, 0, 0}})), {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 0.0, 1.0e-9);
    EXPECT_NEAR(high, 0.0, 1.0e-9);
    EXPECT_NEAR(mold.cavity, mold.core, 1.0e-3);
}

TEST(MoldSplitTest, TubeOnItsSideIsAnUndercut) {
    // Nothing can form the bore across the pull.
    const Shape tube = Cut(Cylinder(10, 50, {{0, 0, 0}, {1, 0, 0}}), Cylinder(6, 60, {{-5, 0, 0}, {1, 0, 0}}));
    ExpectFailure(tube, {}, "undercut");
    // Along the bore it parts at one end, with the bore shut off.
    MoldSpec spec;
    spec.pull = {1, 0, 0};
    const Mold mold = Split(tube, spec);
    EXPECT_TRUE(mold.halves.flat);
    EXPECT_EQ(mold.halves.partingLines.size(), 2U);
}

TEST(MoldSplitTest, SlotShapedBarOnItsSide) {
    // Flat above and below, round at both sides. Its ends come in three pieces each, in one plane.
    const Shape bar = Fuse(Fuse(Box(60, 20, 10, {0, 0, -5}), Cylinder(5, 60, {{0, 0, 0}, {1, 0, 0}})),
                           Cylinder(5, 60, {{0, 20, 0}, {1, 0, 0}}));
    for (const bool wallsToCore : {false, true}) {
        MoldSpec spec;
        spec.wallsToCore = wallsToCore;
        const Mold mold = Split(bar, spec);
        EXPECT_TRUE(mold.halves.flat);
        ASSERT_EQ(mold.halves.partingLines.size(), 1U);
        const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
        EXPECT_NEAR(low, 0.0, 1.0e-9);
        EXPECT_NEAR(high, 0.0, 1.0e-9);
        EXPECT_NEAR(mold.cavity, mold.core, 1.0e-3);
    }

    // Standing on a round side it has no silhouette on its ends, which stay whole.
    const Mold upright = Split(Made(RotateShape(bar, {{}, {1, 0, 0}}, 90.0)), {}, 5.0e-4);
    EXPECT_FALSE(upright.halves.flat);
    EXPECT_GT(upright.cavity, upright.core + 1000.0);
}

TEST(MoldSplitTest, BarOutOfTheSideOfABlock) {
    // The free end of the bar is divided at the height of its axis. The wall it stands out of is cut
    // at that height too, so the parting line steps up from the foot of the block to the bar.
    const Shape part = Fuse(Box(30, 30, 30), Cylinder(5, 40, {{20, 15, 15}, {1, 0, 0}}));
    const Mold mold = Split(part, {});
    EXPECT_FALSE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 0.0, 1.0e-9);
    EXPECT_NEAR(high, 15.0, 1.0e-9);
    // Under the bar and in front of that wall the core stands up to the axis.
    EXPECT_GT(mold.core, 120.0 * 90.0 * 30.0 + 60000.0);
    EXPECT_LT(mold.core, 120.0 * 90.0 * 30.0 + 60.0 * 90.0 * 15.0);

    // The walls that are not cut still follow the setting: here the line runs around the top.
    MoldSpec spec;
    spec.wallsToCore = true;
    const Mold other = Split(part, spec);
    EXPECT_FALSE(other.halves.flat);
    const auto [lowOther, highOther] = HeightRange(other.halves.partingLines[0]);
    EXPECT_NEAR(lowOther, 15.0, 1.0e-9);
    EXPECT_NEAR(highOther, 30.0, 1.0e-9);
    EXPECT_NEAR(other.cavity, mold.core, 1.0e-3); // The same mold upside down: the bar sits in the middle
}

TEST(MoldSplitTest, HalfRoundHandle) {
    // Half a ring, lying flat: its two round ends are divided at the height of the middle.
    const Shape ring = Made(KernelAdapter::MakeTorus(20, 4, {{0, 0, 0}, {0, 0, 1}}));
    const Shape handle = Made(KernelAdapter::Boolean(ring, Box(60, 30, 20, {-30, 0, -10}), BooleanOp::Common));
    const Mold mold = Split(handle, {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[0]).first, 0.0, 1.0e-6);
    EXPECT_NEAR(mold.cavity, mold.core, 1.0e-3);
}

TEST(MoldSplitTest, RingLyingFlat) {
    const Mold mold = Split(Made(KernelAdapter::MakeTorus(20, 5, {{0, 0, 0}, {0, 0, 1}})), {});
    EXPECT_TRUE(mold.halves.flat);
    // Around the outside, and the shut-off in the opening.
    ASSERT_EQ(mold.halves.partingLines.size(), 2U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[1]).first, 0.0, 1.0e-6);
    EXPECT_NEAR(mold.cavity, mold.core, 1.0e-3);
}

TEST(MoldSplitTest, FilletedTopEdges) {
    const Mold mold = Split(WithFillets(Box(40, 30, 20), 4.0, true), {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[0]).second, 0.0, 1.0e-9);
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0, 1.0e-6);
}

TEST(MoldSplitTest, AllEdgesFilleted) {
    const Shape part = WithFillets(Box(40, 30, 20), 4.0, false);
    const Mold mold = Split(part, {});
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    // Where the rounds of the bottom meet the walls.
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 4.0, 1.0e-6);
    EXPECT_NEAR(high, 4.0, 1.0e-6);

    // Seen from the side, the rounds along the pull are divided at their silhouette.
    MoldSpec spec;
    spec.pull = {1, 0, 0};
    const Mold side = Split(part, spec);
    EXPECT_TRUE(side.halves.flat);
    EXPECT_NEAR(HeightRange(side.halves.partingLines[0], spec.pull).first, 4.0, 1.0e-6);
}

TEST(MoldSplitTest, StepInTheUndersideGivesASteppedPartingLine) {
    const Shape part = Cut(Box(40, 30, 20), Box(20, 30, 8));
    const Mold mold = Split(part, {});
    EXPECT_FALSE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 0.0, 1.0e-9);
    EXPECT_NEAR(high, 8.0, 1.0e-9);
    // The core fills the step.
    EXPECT_NEAR(mold.core, 100.0 * 90.0 * 30.0 + 50.0 * 90.0 * 8.0, 1.0e-6);

    // With the walls on the core the line runs flat around the top.
    MoldSpec spec;
    spec.wallsToCore = true;
    const Mold other = Split(part, spec);
    EXPECT_TRUE(other.halves.flat);
    EXPECT_NEAR(HeightRange(other.halves.partingLines[0]).first, 20.0, 1.0e-9);
}

TEST(MoldSplitTest, ArchedPlateHasACurvedPartingLine) {
    const Shape ring = Cut(Cylinder(50, 30, {{0, 0, -40}, {0, 1, 0}}), Cylinder(45, 30, {{0, 0, -40}, {0, 1, 0}}));
    const Shape arch = Made(KernelAdapter::Boolean(ring, Box(60, 30, 20, {-30, 0, 0}), BooleanOp::Common));
    const Mold mold = Split(arch, {}, 5.0e-4);
    EXPECT_FALSE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 0.0, 1.0e-6);
    EXPECT_NEAR(high, 5.0, 1.0e-2); // The crown of the underside
    EXPECT_GT(mold.halves.partingLines[0].size(), 12U);
}

TEST(MoldSplitTest, HoleInACurvedPlateIsShutOff) {
    const Shape ring = Cut(Cylinder(50, 30, {{0, 0, -40}, {0, 1, 0}}), Cylinder(45, 30, {{0, 0, -40}, {0, 1, 0}}));
    const Shape arch = Made(KernelAdapter::Boolean(ring, Box(60, 30, 20, {-30, 0, 0}), BooleanOp::Common));
    const Mold mold = Split(Cut(arch, Cylinder(6, 40, {{8, 15, -10}, {0, 0, 1}})), {}, 5.0e-4);
    ASSERT_EQ(mold.halves.partingLines.size(), 2U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[1]);
    EXPECT_GT(high - low, 1.0) << "the rim of the hole follows the curve of the plate";
}

TEST(MoldSplitTest, BarrelWithFreeFormSkin) {
    std::vector<Shape> sections;
    const double radii[] = {10.0, 15.0, 8.0};
    for (int i = 0; i < 3; ++i) {
        const Plane3 across{{20.0 * i, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        sections.push_back(Made(KernelAdapter::MakeCircleFace(radii[i], across)));
    }
    const Shape barrel = Made(KernelAdapter::Loft(sections));
    const Mold mold = Split(barrel, {});
    // Its silhouette lies at the height of the axis, and its flat ends are divided there.
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    const auto [low, high] = HeightRange(mold.halves.partingLines[0]);
    EXPECT_NEAR(low, 0.0, 1.0e-5);
    EXPECT_NEAR(high, 0.0, 1.0e-5);
    EXPECT_NEAR(mold.cavity, mold.core, 1.0);
}

TEST(MoldSplitTest, PullAlongX) {
    MoldSpec spec;
    spec.pull = {1, 0, 0};
    const Mold mold = Split(Box(40, 30, 20), spec);
    EXPECT_TRUE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    for (const Vec3& point : mold.halves.partingLines[0]) {
        EXPECT_NEAR(point.x, 0.0, 1.0e-9);
    }
    const auto all = KernelAdapter::ComputeBoundingBox(Made(MakeCompound({mold.halves.cavity, mold.halves.core})));
    ASSERT_TRUE(all) << all.error;
    EXPECT_NEAR(all.value.SizeX(), 100.0, 1.0e-3);
    EXPECT_NEAR(all.value.SizeY(), 90.0, 1.0e-3);
    EXPECT_NEAR(all.value.SizeZ(), 80.0, 1.0e-3);
    EXPECT_NEAR(mold.core, 30.0 * 90.0 * 80.0, 1.0e-6);
}

TEST(MoldSplitTest, SlantedPullOnABox) {
    MoldSpec spec;
    spec.pull = {1, 1, 1};
    const Mold mold = Split(Box(40, 30, 20), spec, 5.0e-4);
    EXPECT_FALSE(mold.halves.flat);
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_EQ(mold.halves.partingLines[0].size(), 7U); // Six edges, zigzag around the box
    EXPECT_NEAR(mold.cavity, mold.core, 1.0e-4 * mold.core);
}

TEST(MoldSplitTest, SlantedPullOnATurnedCup) {
    // The cup is turned so that its opening looks against the pull.
    MoldSpec spec;
    spec.pull = {1, 2, 3};
    const double tilt = std::acos(3.0 / std::sqrt(14.0)) * 180.0 / kPi;
    const Shape part = Made(RotateShape(Cup(), {{}, {-2, 1, 0}}, tilt));
    const Mold mold = Split(part, spec, 1.0e-6);
    EXPECT_TRUE(mold.halves.flat);
    EXPECT_NEAR(mold.block.SizeZ(), 80.0, 1.0e-3);
    // The plug of the core stands on a slab of 30 under the part.
    EXPECT_NEAR(mold.core, mold.block.SizeX() * mold.block.SizeY() * 30.0 + 34.0 * 24.0 * 17.0, 1.0);
}

TEST(MoldSplitTest, ShrinkageMakesTheMoldLarger) {
    MoldSpec spec;
    spec.shrinkage = 2.0;
    const Mold mold = Split(Box(40, 30, 20, {10, 10, 10}), spec);
    EXPECT_NEAR(mold.block.SizeX(), 40.8 + 60.0, 1.0e-3);
    EXPECT_NEAR(mold.block.SizeY(), 30.6 + 60.0, 1.0e-3);
    EXPECT_NEAR(mold.block.SizeZ(), 20.4 + 60.0, 1.0e-3);
    // Around the world origin: the bottom of the part moves from 10 to 10.2.
    ASSERT_EQ(mold.halves.partingLines.size(), 1U);
    EXPECT_NEAR(HeightRange(mold.halves.partingLines[0]).first, 10.2, 1.0e-9);
    EXPECT_NEAR(mold.cavity, 100.8 * 90.6 * 50.4 - 24000.0 * 1.02 * 1.02 * 1.02, 1.0e-6);
}

TEST(MoldSplitTest, LeavesThePartAlone) {
    const Shape part = Made(KernelAdapter::MakeSphere(15, {5, 5, 5}));
    const auto before = KernelAdapter::SerializeBrep(part);
    MoldSpec spec;
    spec.pull = {1, 2, 3};
    ASSERT_TRUE(SplitMold(part, spec));
    const auto after = KernelAdapter::SerializeBrep(part);
    ASSERT_TRUE(before && after);
    EXPECT_EQ(before.value, after.value);
}

TEST(MoldSplitTest, HoleInASideWallIsAnUndercut) {
    const Shape part = Cut(Box(40, 30, 20), Cylinder(4, 60, {{-10, 15, 10}, {1, 0, 0}}));
    ExpectFailure(part, {}, "undercut");
    MoldSpec spec;
    spec.wallsToCore = true;
    ExpectFailure(part, spec, "Draft Analysis");
    // Along the hole it comes out.
    spec.pull = {1, 0, 0};
    EXPECT_TRUE(SplitMold(part, spec));
}

TEST(MoldSplitTest, OverhangIsAnUndercut) {
    const Shape mushroom = Fuse(Fuse(Box(40, 40, 5), Box(10, 10, 10, {15, 15, 5})), Box(30, 30, 5, {5, 5, 15}));
    ExpectFailure(mushroom, {}, "undercut");
    // A ring standing on its edge has its opening across the pull.
    ExpectFailure(Made(KernelAdapter::MakeTorus(20, 5, {{0, 0, 0}, {1, 0, 0}})), {}, "undercut");
}

TEST(MoldSplitTest, HollowBoxFails) {
    const Shape hollow = Cut(Box(40, 30, 20), Box(20, 10, 10, {10, 10, 5}));
    ExpectFailure(hollow, {}, "hollow");
}

TEST(MoldSplitTest, BadInputFails) {
    const Shape box = Box(40, 30, 20);
    for (const double margin : {0.0, -5.0}) {
        MoldSpec side;
        side.sideMargin = margin;
        ExpectFailure(box, side, "margins");
        MoldSpec cavity;
        cavity.cavityMargin = margin;
        ExpectFailure(box, cavity, "margins");
        MoldSpec core;
        core.coreMargin = margin;
        ExpectFailure(box, core, "margins");
    }
    MoldSpec still;
    still.pull = {0, 0, 0};
    ExpectFailure(box, still, "pull direction");
    MoldSpec shrunk;
    shrunk.shrinkage = -100.0;
    ExpectFailure(box, shrunk, "shrinkage");

    ExpectFailure(Shape(), {}, "no part");
    ExpectFailure(Made(KernelAdapter::MakeRectangleFace(10, 10)), {}, "solid");
    ExpectFailure(Made(MakeCompound({box, Box(5, 5, 5, {100, 0, 0})})), {}, "one solid");
}

} // namespace
