#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using namespace spark3d::sheetmetal;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::ProfileCurve;
using spark3d::kernel::Shape;
using spark3d::kernel::SketchCurveKind;
using spark3d::kernel::Vec3;

namespace {

constexpr double kT = 2.0;

Shape Plate(double length = 100.0, double width = 50.0) {
    return KernelAdapter::MakeBox(length, width, kT).value;
}

/// The straight edge whose middle is closest to `middle`.
int EdgeAt(const Shape& shape, const Vec3& middle) {
    int best = -1;
    double nearest = 1.0e9;
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        const double d = std::hypot(edge.midpoint.x - middle.x, edge.midpoint.y - middle.y,
                                    edge.midpoint.z - middle.z);
        if (edge.curveType == spark3d::kernel::EdgeCurveType::Line && d < nearest) {
            nearest = d;
            best = edge.index;
        }
    }
    return best;
}

Shape Apply(const Shape& sheet, const EdgeFold& fold) {
    Shape rest = sheet;
    if (fold.removed) {
        rest = KernelAdapter::Boolean(rest, fold.removed, BooleanOp::Cut).value;
    }
    const auto joined = KernelAdapter::Boolean(rest, fold.added, BooleanOp::Fuse);
    EXPECT_TRUE(joined.ok) << joined.error;
    const auto report = KernelAdapter::Validate(joined.value);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
    return joined.value;
}

Shape WithFlange(const Shape& sheet, const std::vector<Vec3>& edges, double length = 25.0, double angle = 90.0,
                 EdgeFoldSpec spec = {}) {
    for (const auto& at : edges) {
        spec.edges.push_back(EdgeAt(sheet, at));
    }
    const auto step = SheetMetalEngine::FlangeStep(length, angle, 2.0, kT);
    EXPECT_TRUE(step.ok) << step.error;
    spec.steps = {step.value};
    const auto fold = SheetMetalEngine::FoldAtEdges(sheet, spec, SheetMetalRule{});
    EXPECT_TRUE(fold.ok) << fold.error;
    return fold ? Apply(sheet, fold.value) : Shape();
}

Shape WithHole(const Shape& sheet, const Vec3& at, const Vec3& direction, double diameter) {
    const auto tool = KernelAdapter::MakeCylinder(0.5 * diameter, 40.0);
    EXPECT_TRUE(tool.ok);
    Shape placed = tool.value;
    if (direction.x != 0.0) {
        placed = spark3d::kernel::RotateShape(placed, {{0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}, 90.0).value;
    }
    placed = spark3d::kernel::TranslateShape(placed, {at.x - 20.0 * direction.x, at.y, at.z - 20.0 * direction.z}).value;
    const auto cut = KernelAdapter::Boolean(sheet, placed, BooleanOp::Cut);
    EXPECT_TRUE(cut.ok) << cut.error;
    return cut.value;
}

spark3d::kernel::Result<FlatPattern> Unfold(const Shape& sheet, double kFactor = 0.5, int stationary = -1) {
    UnfoldOptions options;
    options.kFactor = kFactor;
    options.stationaryFace = stationary;
    const auto development = SheetMetalEngine::Develop(sheet, options);
    if (!development) {
        return spark3d::kernel::Result<FlatPattern>::Failure(development.error);
    }
    return SheetMetalEngine::MakeFlatPattern(development.value);
}

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

int CountCurves(const FlatPattern& flat, SketchCurveKind kind) {
    return static_cast<int>(std::count_if(flat.outline.begin(), flat.outline.end(),
                                          [&](const ProfileCurve& c) { return c.kind == kind; }));
}

TEST(SheetMetalTest, BendMathFollowsTheFormulas) {
    const double allowance = std::numbers::pi / 2.0 * (3.0 + 0.44 * 2.0);
    EXPECT_NEAR(SheetMetalEngine::ComputeBendAllowance(3.0, 2.0, 90.0, 0.44), allowance, 1.0e-9);
    EXPECT_NEAR(SheetMetalEngine::ComputeOutsideSetback(3.0, 2.0, 90.0), 5.0, 1.0e-9);
    EXPECT_NEAR(SheetMetalEngine::ComputeBendDeduction(3.0, 2.0, 90.0, 0.44), 10.0 - allowance, 1.0e-9);
    EXPECT_NEAR(SheetMetalEngine::ComputeOutsideSetback(2.0, 2.0, 180.0), 4.0, 1.0e-9);
}

TEST(SheetMetalTest, FlatPlateUnfoldsToItself) {
    const auto flat = Unfold(Plate());
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(flat.value.lengthMm, 100.0, 1.0e-6);
    EXPECT_NEAR(flat.value.widthMm, 50.0, 1.0e-6);
    EXPECT_NEAR(flat.value.thicknessMm, kT, 1.0e-6);
    EXPECT_EQ(flat.value.outline.size(), 4U);
    EXPECT_TRUE(flat.value.bends.empty());
}

TEST(SheetMetalTest, FlangeHasTheRequestedSizeAndUnfoldsByTheBendAllowance) {
    const Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}});
    const auto box = KernelAdapter::ComputeBoundingBox(part).value;
    EXPECT_NEAR(box.SizeZ(), 25.0, 1.0e-3);
    EXPECT_NEAR(box.SizeX(), 104.0, 1.0e-3); // sheet + R + t

    const auto flat = Unfold(part, 0.44);
    ASSERT_TRUE(flat.ok) << flat.error;
    const double allowance = std::numbers::pi / 2.0 * (2.0 + 0.44 * 2.0);
    EXPECT_NEAR(flat.value.lengthMm, 100.0 + allowance + 21.0, 1.0e-4);
    EXPECT_NEAR(flat.value.widthMm, 50.0, 1.0e-4);
    EXPECT_EQ(flat.value.outline.size(), 4U);
    ASSERT_EQ(flat.value.bends.size(), 1U);
    const FlatBend& bend = flat.value.bends[0];
    EXPECT_NEAR(bend.angleDeg, 90.0, 1.0e-3);
    EXPECT_NEAR(bend.radiusMm, 2.0, 1.0e-6);
    EXPECT_NEAR(bend.bendAllowanceMm, allowance, 1.0e-3);
    EXPECT_TRUE(bend.up);
    ASSERT_EQ(bend.lines.size(), 1U);
    EXPECT_NEAR(bend.lines[0].first.u, 100.0 + 0.5 * allowance, 1.0e-3);
    EXPECT_NEAR(std::abs(bend.lines[0].first.v - bend.lines[0].second.v), 50.0, 1.0e-3);
}

TEST(SheetMetalTest, UnfoldingKeepsTheVolume) {
    // With K = 0.5 the neutral line is in the middle of the sheet, so nothing is gained or lost.
    for (const double angle : {30.0, 90.0, 120.0}) {
        for (const auto relief : {BendReliefType::None, BendReliefType::Rectangular, BendReliefType::Round}) {
            EdgeFoldSpec spec;
            spec.relief = relief;
            spec.width = FlangeWidth::Offsets;
            spec.startOffsetMm = 10.0;
            spec.endOffsetMm = 5.0;
            const Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}}, 25.0, angle, spec);
            const auto flat = Unfold(part);
            ASSERT_TRUE(flat.ok) << flat.error << " angle " << angle;
            EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(part), 1.0e-2) << "angle " << angle;
        }
    }
}

TEST(SheetMetalTest, CornerReliefsOfTheFirstVersionsAreKept) {
    for (const auto relief : {BendReliefType::Rectangular, BendReliefType::Round}) {
        EdgeFoldSpec spec;
        spec.relief = relief;
        spec.cornerReliefs = true;
        const Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}}, 25.0, 90.0, spec);
        const double slot = relief == BendReliefType::Rectangular ? 1.0 * 3.0 : std::numbers::pi / 4.0;
        const Shape plain = WithFlange(Plate(), {{100.0, 25.0, kT}});
        EXPECT_NEAR(Volume(plain) - Volume(part), 2.0 * slot * kT, 1.0e-3);
        EXPECT_TRUE(Unfold(part).ok) << Unfold(part).error;
    }
}

TEST(SheetMetalTest, FlangesGoOnAnyEdgeAndOnOtherFlanges) {
    Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}, {0.0, 25.0, kT}, {50.0, 0.0, kT}, {50.0, 50.0, kT}});
    auto flat = Unfold(part);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 4U);
    EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(part), 1.0e-2);

    // A second flange at the upper end of the first one, folded the other way
    Shape step = WithFlange(Plate(), {{100.0, 25.0, kT}});
    step = WithFlange(step, {{104.0, 25.0, 25.0}});
    flat = Unfold(step);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 2U);
    EXPECT_NE(flat.value.bends[0].up, flat.value.bends[1].up);
    EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(step), 1.0e-2);
}

TEST(SheetMetalTest, FlangeFoldsToThePickedSideUnlessItIsFlipped) {
    const auto top = KernelAdapter::ComputeBoundingBox(WithFlange(Plate(), {{100.0, 25.0, kT}})).value;
    const auto bottom = KernelAdapter::ComputeBoundingBox(WithFlange(Plate(), {{100.0, 25.0, 0.0}})).value;
    EdgeFoldSpec spec;
    spec.flipped = true;
    const auto flipped =
        KernelAdapter::ComputeBoundingBox(WithFlange(Plate(), {{100.0, 25.0, kT}}, 25.0, 90.0, spec)).value;
    EXPECT_NEAR(top.max.z, 25.0, 1.0e-3);
    EXPECT_NEAR(bottom.min.z, kT - 25.0, 1.0e-3);
    EXPECT_NEAR(flipped.min.z, kT - 25.0, 1.0e-3);
}

TEST(SheetMetalTest, BendPositionKeepsTheOuterSize) {
    EdgeFoldSpec spec;
    spec.position = BendPosition::MaterialInside;
    // All four sides meet at the corners and are mitered there.
    const Shape tray = WithFlange(
        Plate(), {{100.0, 25.0, kT}, {0.0, 25.0, kT}, {50.0, 0.0, kT}, {50.0, 50.0, kT}}, 25.0, 90.0, spec);
    auto box = KernelAdapter::ComputeBoundingBox(tray).value;
    EXPECT_NEAR(box.SizeX(), 100.0, 1.0e-3);
    EXPECT_NEAR(box.SizeY(), 50.0, 1.0e-3);
    const auto flat = Unfold(tray);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 4U);

    spec.position = BendPosition::MaterialOutside;
    box = KernelAdapter::ComputeBoundingBox(WithFlange(Plate(), {{100.0, 25.0, kT}}, 25.0, 90.0, spec)).value;
    EXPECT_NEAR(box.SizeX(), 100.0 + kT, 1.0e-3);
}

TEST(SheetMetalTest, HolesStayInTheFlatPattern) {
    Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}});
    part = WithHole(part, {30.0, 25.0, 1.0}, {0.0, 0.0, 1.0}, 8.0);  // in the sheet
    part = WithHole(part, {103.0, 20.0, 15.0}, {1.0, 0.0, 0.0}, 6.0); // in the flange
    const auto flat = Unfold(part);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(CountCurves(flat.value, SketchCurveKind::Circle), 2);
    EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(part), 1.0e-2);
    const double allowance = std::numbers::pi / 2.0 * 3.0;
    for (const auto& curve : flat.value.outline) {
        if (curve.kind == SketchCurveKind::Circle && curve.radius < 3.5) {
            EXPECT_NEAR(curve.points[0].u, 100.0 + allowance + (15.0 - 4.0), 1.0e-3);
            EXPECT_NEAR(curve.points[0].v, 20.0, 1.0e-3);
        }
    }
}

TEST(SheetMetalTest, CutoutAcrossABendPartsItsLine) {
    Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}});
    const auto cutter = KernelAdapter::MakeBox(20.0, 10.0, 20.0);
    const auto placed = spark3d::kernel::TranslateShape(cutter.value, {90.0, 20.0, -5.0});
    part = KernelAdapter::Boolean(part, placed.value, BooleanOp::Cut).value;
    const auto flat = Unfold(part);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 1U);
    ASSERT_EQ(flat.value.bends[0].lines.size(), 2U);
    for (const auto& [a, b] : flat.value.bends[0].lines) {
        EXPECT_NEAR(std::abs(a.v - b.v), 20.0, 1.0e-3);
    }

    // A round hole that is cut through the bend after folding
    const Shape drilled = WithHole(WithFlange(Plate(), {{100.0, 25.0, kT}}), {100.0, 25.0, 1.0}, {0.0, 0.0, 1.0}, 10.0);
    const auto round = Unfold(drilled);
    ASSERT_TRUE(round.ok) << round.error;
    EXPECT_GT(CountCurves(round.value, SketchCurveKind::Spline), 0);
    EXPECT_EQ(round.value.bends[0].lines.size(), 2U);
}

TEST(SheetMetalTest, CountersinkGivesTheThroughHoleAndItsWideEnd) {
    spark3d::kernel::HoleSpec hole;
    hole.type = spark3d::kernel::HoleType::Countersink;
    hole.axis = {{30.0, 25.0, kT}, {0.0, 0.0, -1.0}};
    hole.diameter = 5.0;
    hole.csinkDiameter = 8.0;
    hole.throughAll = true;
    const auto part = KernelAdapter::MakeHole(WithFlange(Plate(), {{100.0, 25.0, kT}}), hole);
    ASSERT_TRUE(part.ok) << part.error;
    const auto flat = Unfold(part.value);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(CountCurves(flat.value, SketchCurveKind::Circle), 1);
    for (const auto& curve : flat.value.outline) {
        if (curve.kind == SketchCurveKind::Circle) {
            EXPECT_NEAR(curve.radius, 2.5, 1.0e-6);
        }
    }
    ASSERT_EQ(flat.value.forms.size(), 1U);
    EXPECT_NEAR(flat.value.forms[0].radius, 4.0, 1.0e-6);
}

TEST(SheetMetalTest, HemsHaveTheirLengthAndGap) {
    const auto size = [](HemKind kind, double length, double gap, double radius, double angle) {
        const auto steps = SheetMetalEngine::HemSteps(kind, length, gap, radius, angle, kT);
        EXPECT_TRUE(steps.ok) << steps.error;
        EdgeFoldSpec spec;
        spec.edges = {EdgeAt(Plate(), {100.0, 25.0, kT})};
        spec.steps = steps.value;
        const auto fold = SheetMetalEngine::FoldAtEdges(Plate(), spec, SheetMetalRule{});
        EXPECT_TRUE(fold.ok) << fold.error;
        const Shape part = Apply(Plate(), fold.value);
        const auto flat = Unfold(part);
        EXPECT_TRUE(flat.ok) << flat.error;
        EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(part), 0.05);
        return KernelAdapter::ComputeBoundingBox(part).value;
    };
    auto box = size(HemKind::Single, 12.0, 3.0, 0.0, 0.0);
    EXPECT_NEAR(box.SizeX(), 103.5, 1.0e-3);
    EXPECT_NEAR(box.SizeZ(), 2.0 * kT + 3.0, 1.0e-3);
    box = size(HemKind::Double, 20.0, 0.5, 0.0, 0.0);
    EXPECT_NEAR(box.SizeZ(), 3.0 * kT + 1.0, 1.0e-3);
    box = size(HemKind::Rolled, 0.0, 0.0, 4.0, 270.0);
    EXPECT_NEAR(box.SizeZ(), 2.0 * (4.0 + kT), 1.0e-3);
    size(HemKind::Teardrop, 15.0, 0.2, 2.0, 0.0);
    EXPECT_FALSE(SheetMetalEngine::HemSteps(HemKind::Rolled, 0.0, 0.0, 4.0, 330.0, kT).ok);
}

TEST(SheetMetalTest, FlangeWithoutARadiusStillUnfolds) {
    EdgeFoldSpec spec;
    spec.edges = {EdgeAt(Plate(), {100.0, 25.0, kT})};
    spec.steps = {{90.0, 0.0, 20.0}};
    const auto fold = SheetMetalEngine::FoldAtEdges(Plate(), spec, SheetMetalRule{});
    ASSERT_TRUE(fold.ok) << fold.error;
    const Shape part = Apply(Plate(), fold.value);
    const auto flat = Unfold(part);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(flat.value.areaMm2 * kT, Volume(part), 1.0e-2);
}

TEST(SheetMetalTest, ProblemsAreExplained) {
    const auto tooShort = SheetMetalEngine::FlangeStep(3.0, 90.0, 2.0, kT);
    EXPECT_FALSE(tooShort.ok);
    EXPECT_NE(tooShort.error.find("too short"), std::string::npos) << tooShort.error;

    // A block on the sheet is not part of the sheet.
    for (const double z : {-10.0, 1.0}) {
        const auto block =
            spark3d::kernel::TranslateShape(KernelAdapter::MakeBox(10.0, 10.0, 10.5).value, {20.0, 20.0, z});
        const auto lump = KernelAdapter::Boolean(Plate(), block.value, BooleanOp::Fuse);
        const auto flat = Unfold(lump.value);
        EXPECT_FALSE(flat.ok);
        EXPECT_NE(flat.error.find("same thickness"), std::string::npos) << flat.error;
    }

    // The fold would hit the flange that is already there.
    Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}});
    EdgeFoldSpec spec;
    spec.edges = {EdgeAt(part, {100.0 + 2.0, 25.0, 25.0})};
    spec.steps = {{90.0, 2.0, 50.0}, {90.0, 2.0, 100.0}};
    const auto hit = SheetMetalEngine::FoldAtEdges(part, spec, SheetMetalRule{});
    EXPECT_FALSE(hit.ok);
}

TEST(SheetMetalTest, DxfHasTheOutlineAndTheBends) {
    Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}, {0.0, 25.0, 0.0}});
    part = WithHole(part, {30.0, 25.0, 1.0}, {0.0, 0.0, 1.0}, 8.0);
    const auto flat = Unfold(part);
    ASSERT_TRUE(flat.ok) << flat.error;
    const auto dir = std::filesystem::temp_directory_path() / "spark3d_sheet_metal_tests";
    const auto path = dir / "flat.dxf";
    ASSERT_TRUE(SheetMetalEngine::ExportFlatPatternDxf(flat.value, path).ok);
    std::ostringstream text;
    text << std::ifstream(path).rdbuf();
    const std::string dxf = text.str();
    EXPECT_NE(dxf.find("9\n$INSUNITS\n70\n4\n"), std::string::npos);
    EXPECT_NE(dxf.find("0\nCIRCLE\n8\nOUTLINE"), std::string::npos);
    EXPECT_NE(dxf.find("0\nLINE\n8\nBEND_UP"), std::string::npos);
    EXPECT_NE(dxf.find("0\nLINE\n8\nBEND_DOWN"), std::string::npos);
    EXPECT_TRUE(spark3d::io::IoPipeline::ImportDxf(path).ok);
    EXPECT_FALSE(SheetMetalEngine::ExportFlatPatternDxf(flat.value, dir).ok);
}

} // namespace
