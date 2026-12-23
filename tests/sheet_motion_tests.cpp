// A sheet on its way from the folded part to the flat sheet.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

using namespace spark3d::sheetmetal;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Plane3;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;

namespace {

constexpr double kT = 2.0;

int EdgeAt(const Shape& shape, const Vec3& middle) {
    int best = -1;
    double nearest = 0.05;
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        const double d = std::hypot(edge.midpoint.x - middle.x, edge.midpoint.y - middle.y, edge.midpoint.z - middle.z);
        if (d < nearest) {
            nearest = d;
            best = edge.index;
        }
    }
    EXPECT_GE(best, 0) << "No edge there";
    return best;
}

Shape Folded(const Shape& sheet, const Vec3& edge, const std::vector<FoldStep>& steps) {
    EdgeFoldSpec spec;
    spec.edges = {EdgeAt(sheet, edge)};
    spec.steps = steps;
    const auto fold = SheetMetalEngine::FoldAtEdges(sheet, spec, SheetMetalRule{});
    EXPECT_TRUE(fold.ok) << fold.error;
    return KernelAdapter::Boolean(sheet, fold.value.added, BooleanOp::Fuse).value;
}

Shape Plate() {
    return KernelAdapter::MakeBox(100.0, 50.0, kT).value;
}

Shape WithHole(const Shape& sheet, const Vec3& at, double diameter) {
    const auto tool =
        spark3d::kernel::TranslateShape(KernelAdapter::MakeCylinder(0.5 * diameter, 40.0).value, {at.x, at.y, at.z - 20.0});
    return KernelAdapter::Boolean(sheet, tool.value, BooleanOp::Cut).value;
}

struct Unfolded {
    FlatPattern pattern;
    SheetMotion motion;
};

Unfolded Unfold(const Shape& sheet) {
    UnfoldOptions options;
    options.kFactor = 0.5;
    const auto development = SheetMetalEngine::Develop(sheet, options);
    EXPECT_TRUE(development.ok) << development.error;
    const auto pattern = SheetMetalEngine::MakeFlatPattern(development.value);
    EXPECT_TRUE(pattern.ok) << pattern.error;
    const auto motion = SheetMetalEngine::MakeMotion(development.value);
    EXPECT_TRUE(motion.ok) << motion.error;
    return {pattern.value, motion.value};
}

/// What the triangles enclose. They must all face outwards for this.
double VolumeOf(const SheetMotion& motion, const SheetMotion::Step& step) {
    double volume = 0.0;
    for (const auto& [a, b, c] : motion.Triangles()) {
        const auto& p = step.points[a];
        const auto& q = step.points[b];
        const auto& r = step.points[c];
        volume += (double{p[0]} * (double{q[1]} * r[2] - double{q[2]} * r[1]) -
                   double{p[1]} * (double{q[0]} * r[2] - double{q[2]} * r[0]) +
                   double{p[2]} * (double{q[0]} * r[1] - double{q[1]} * r[0])) /
                  6.0;
    }
    return volume;
}

struct Extent {
    Vec3 low{1.0e9, 1.0e9, 1.0e9};
    Vec3 high{-1.0e9, -1.0e9, -1.0e9};
};

/// The size of a step along the axes of a plane.
Extent ExtentOf(const SheetMotion::Step& step, const Plane3& plane) {
    const Vec3& n = plane.normal;
    const Vec3& x = plane.xDir;
    const Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    Extent extent;
    for (const auto& p : step.points) {
        const Vec3 d{p[0] - plane.origin.x, p[1] - plane.origin.y, p[2] - plane.origin.z};
        const Vec3 at{d.x * x.x + d.y * x.y + d.z * x.z, d.x * y.x + d.y * y.y + d.z * y.z,
                      d.x * n.x + d.y * n.y + d.z * n.z};
        extent.low = {std::min(extent.low.x, at.x), std::min(extent.low.y, at.y), std::min(extent.low.z, at.z)};
        extent.high = {std::max(extent.high.x, at.x), std::max(extent.high.y, at.y), std::max(extent.high.z, at.z)};
    }
    return extent;
}

/// The part must look like itself at first, and be the flat pattern in the end.
/// In between, nothing may tear or shrink.
void ExpectGoodMotion(const Shape& sheet, double formHeight = 0.0) {
    const auto [pattern, motion] = Unfold(sheet);
    const auto folded = motion.At(0.0);
    const auto flat = motion.At(1.0);
    ASSERT_FALSE(folded.points.empty());
    ASSERT_EQ(folded.points.size(), flat.points.size());
    ASSERT_EQ(folded.points.size(), folded.normals.size());

    const double volume = KernelAdapter::ComputeVolume(sheet).value;
    const auto box = KernelAdapter::ComputeBoundingBox(sheet).value;
    const auto start = ExtentOf(folded, Plane3{});
    EXPECT_NEAR(start.low.x, box.min.x, 0.05);
    EXPECT_NEAR(start.high.x, box.max.x, 0.05);
    EXPECT_NEAR(start.low.z, box.min.z, 0.05);
    EXPECT_NEAR(start.high.z, box.max.z, 0.05);
    EXPECT_NEAR(VolumeOf(motion, folded), volume, 0.01 * volume);

    const auto end = ExtentOf(flat, pattern.place);
    EXPECT_NEAR(end.low.x, 0.0, 0.01);
    EXPECT_NEAR(end.low.y, 0.0, 0.01);
    EXPECT_NEAR(end.high.x, pattern.lengthMm, 0.01);
    EXPECT_NEAR(end.high.y, pattern.widthMm, 0.01);
    EXPECT_NEAR(end.low.z, -kT, 0.01 + formHeight);
    EXPECT_NEAR(end.high.z, 0.0, 0.01 + formHeight);
    EXPECT_NEAR(VolumeOf(motion, flat), volume,
                0.01 * volume); // The neutral line is in the middle.

    for (const double part : {0.25, 0.5, 0.75}) {
        const auto step = motion.At(part);
        EXPECT_NEAR(VolumeOf(motion, step), volume, 0.03 * volume) << part;
        for (const auto& triangle : motion.Triangles()) {
            for (std::size_t i = 0; i < 3; ++i) {
                const auto a = triangle[i];
                const auto b = triangle[(i + 1) % 3];
                const auto length = [&](const SheetMotion::Step& s) {
                    return std::hypot(double{s.points[a][0]} - s.points[b][0], double{s.points[a][1]} - s.points[b][1],
                                      double{s.points[a][2]} - s.points[b][2]);
                };
                ASSERT_LE(length(step), 1.8 * std::max(length(folded), length(flat)) + 0.01) << part;
            }
        }
        for (const auto& normal : step.normals) {
            ASSERT_NEAR(std::hypot(normal[0], normal[1], normal[2]), 1.0, 1.0e-3);
        }
    }
}

const std::vector<FoldStep> kWall{{90.0, 2.0, 21.0}};

} // namespace

TEST(SheetMotionTest, FlangesOpenAndEndAsTheFlatPattern) {
    auto part = Folded(Plate(), {100.0, 25.0, kT}, kWall);
    ExpectGoodMotion(part);
    part = Folded(part, {0.0, 25.0, kT}, {{120.0, 2.0, 15.0}});
    ExpectGoodMotion(part);
    // A lip on the wall, so that one bend carries another
    part = Folded(part, {102.0, 25.0, 25.0}, {{90.0, 2.0, 8.0}});
    ExpectGoodMotion(part);
}

TEST(SheetMotionTest, HolesComeAlong) {
    auto part = Folded(Plate(), {100.0, 25.0, kT}, kWall);
    part = WithHole(part, {40.0, 25.0, 0.0}, 12.0);
    part = WithHole(part, {101.0, 25.0, 0.0}, 9.0); // Through the bend
    ExpectGoodMotion(part);
}

TEST(SheetMotionTest, TheLayersOfAClosedHemStayApart) {
    const auto part = Folded(Plate(), {100.0, 25.0, kT}, {{180.0, 0.01, 12.0}});
    ExpectGoodMotion(part);
}

TEST(SheetMotionTest, BendLinesAndEdgesMoveWithTheSheet) {
    const auto part = Folded(Folded(Plate(), {100.0, 25.0, kT}, kWall), {0.0, 25.0, kT}, kWall);
    const auto [pattern, motion] = Unfold(part);
    ASSERT_EQ(motion.BendLines().size(), 2U);
    EXPECT_EQ(motion.Edges().size(), KernelAdapter::EnumerateEdges(part).size());
    const auto flat = motion.At(1.0);
    for (const auto& line : motion.BendLines()) {
        const auto& row = pattern.bends.at(static_cast<std::size_t>(line.bend));
        ASSERT_EQ(row.lines.size(), 1U);
        const auto& a = flat.points[line.from];
        const auto& b = flat.points[line.to];
        const double length = std::hypot(double{a[0]} - b[0], double{a[1]} - b[1], double{a[2]} - b[2]);
        EXPECT_NEAR(length, 50.0, 0.01);
        const auto& [from, to] = row.lines.front();
        const Vec3& o = pattern.place.origin;
        const Vec3& x = pattern.place.xDir;
        const double u = (a[0] - o.x) * x.x + (a[1] - o.y) * x.y + (a[2] - o.z) * x.z;
        EXPECT_NEAR(u, from.u, 0.01);
        EXPECT_NEAR(to.u, from.u, 1.0e-6);
    }
    EXPECT_FALSE(SheetMetalEngine::MakeMotion(nullptr).ok);
}

TEST(SheetMotionTest, AConvertedBoxAndARolledSheetOpenToo) {
    const auto solid = KernelAdapter::MakeBox(80.0, 60.0, 30.0).value;
    ConvertSpec cover;
    for (const auto& face : KernelAdapter::EnumerateFaces(solid)) {
        if (face.normal.z < -0.999) {
            cover.baseFace = face.index;
        }
    }
    const auto box = SheetMetalEngine::ConvertSolid(solid, cover);
    ASSERT_TRUE(box.ok) << box.error;
    ExpectGoodMotion(box.value.shape);

    RollFlangeSpec spec;
    spec.axis = {{0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    spec.side = SheetSide::Right;
    spark3d::kernel::ProfileCurve line;
    line.points = {{20.0, 0.0}, {20.0, 40.0}};
    const auto half = SheetMetalEngine::MakeContourRoll({line}, Plane3{}, spec);
    ASSERT_TRUE(half.ok) << half.error;
    ExpectGoodMotion(half.value);
}

TEST(SheetMotionTest, ADimpleKeepsItsHeight) {
    const auto plate = Plate();
    PunchSpec spec;
    spec.kind = PunchKind::Dimple;
    for (const auto& face : KernelAdapter::EnumerateFaces(plate)) {
        if (face.normal.z > 0.999) {
            spec.face = face.index;
        }
    }
    spec.places = {{50.0, 25.0, kT}};
    spec.lengthMm = 20.0;
    spec.heightMm = 3.0;
    const auto punch = SheetMetalEngine::Punch(plate, spec);
    ASSERT_TRUE(punch.ok) << punch.error;
    const auto rest = KernelAdapter::Boolean(plate, punch.value.removed, BooleanOp::Cut).value;
    const auto dimpled = KernelAdapter::Boolean(rest, punch.value.added, BooleanOp::Fuse).value;
    const auto part = Folded(dimpled, {100.0, 25.0, kT}, kWall);
    ExpectGoodMotion(part, 3.0);
    EXPECT_EQ(Unfold(part).pattern.forms.size(), 1U); // The border of the dimple
}
