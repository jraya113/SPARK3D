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
    box = size(HemKind::Rope, 25.0, 0.5, 3.0, 0.0);
    EXPECT_NEAR(box.SizeX(), 100.0 + 3.0 + kT, 1.0e-3);
    EXPECT_NEAR(box.SizeZ(), 2.0 * (3.0 + kT), 1.0e-3);
    EXPECT_FALSE(SheetMetalEngine::HemSteps(HemKind::Rope, 25.0, 7.0, 3.0, 0.0, kT).ok) << "the gap is wider than the roll";
    EXPECT_FALSE(SheetMetalEngine::HemSteps(HemKind::Rope, 8.0, 0.5, 3.0, 0.0, kT).ok);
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

int FaceAt(const Shape& shape, const Vec3& center, const Vec3& normal) {
    int best = -1;
    double nearest = 1.0e9;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        const double d = std::hypot(face.centroid.x - center.x, face.centroid.y - center.y, face.centroid.z - center.z);
        const double match = face.normal.x * normal.x + face.normal.y * normal.y + face.normal.z * normal.z;
        if (match > 0.99 && d < nearest) {
            nearest = d;
            best = face.index;
        }
    }
    return best;
}

ProfileCurve LineOf(double u1, double v1, double u2, double v2) {
    return {SketchCurveKind::Line, {{u1, v1}, {u2, v2}}, 0.0};
}

ContourSpec Contour(SheetSide side) {
    ContourSpec spec;
    spec.side = side;
    return spec;
}

TEST(SheetMetalTest, ContourFlangeRoundsTheCornersOfItsSection) {
    // A U with an outer size of 60 by 30, drawn along its outside. Left is the inside.
    const std::vector<ProfileCurve> section{LineOf(0, 30, 0, 0), LineOf(0, 0, 60, 0), LineOf(60, 0, 60, 30)};
    const auto made = SheetMetalEngine::MakeContourFlange(section, {}, Contour(SheetSide::Left));
    ASSERT_TRUE(made.ok) << made.error;
    const auto box = KernelAdapter::ComputeBoundingBox(made.value).value;
    EXPECT_NEAR(box.SizeX(), 60.0, 1.0e-3);
    EXPECT_NEAR(box.SizeY(), 30.0, 1.0e-3);
    EXPECT_NEAR(box.SizeZ(), 50.0, 1.0e-3);

    const auto flat = Unfold(made.value, 0.44);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 2U);
    EXPECT_NEAR(flat.value.bends[0].radiusMm, 2.0, 1.0e-6);
    const double allowance = std::numbers::pi / 2.0 * (2.0 + 0.44 * 2.0);
    EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), 26.0 + 52.0 + 26.0 + 2.0 * allowance, 1.0e-3);
}

TEST(SheetMetalTest, ContourFlangeTakesEverySideAndArcs) {
    const std::vector<ProfileCurve> section{LineOf(0, 30, 0, 0), LineOf(0, 0, 60, 0)};
    const auto outside = SheetMetalEngine::MakeContourFlange(section, {}, Contour(SheetSide::Right));
    ASSERT_TRUE(outside.ok) << outside.error;
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(outside.value).value.SizeX(), 62.0, 1.0e-3);
    const auto middle = SheetMetalEngine::MakeContourFlange(section, {}, Contour(SheetSide::Middle));
    ASSERT_TRUE(middle.ok) << middle.error;
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(middle.value).value.SizeX(), 61.0, 1.0e-3);

    // A quarter circle that joins two lines smoothly
    const std::vector<ProfileCurve> smooth{
        LineOf(10, 0, 40, 0), {SketchCurveKind::Arc, {{10, 10}, {0, 10}, {10, 0}}, 0.0}, LineOf(0, 10, 0, 40)};
    ContourSpec spec = Contour(SheetSide::Middle);
    spec.symmetric = true;
    const auto curved = SheetMetalEngine::MakeContourFlange(smooth, {}, spec);
    ASSERT_TRUE(curved.ok) << curved.error;
    const auto flat = Unfold(curved.value, 0.5);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), 60.0 + 5.0 * std::numbers::pi, 1.0e-3);
}

TEST(SheetMetalTest, ContourFlangeExplainsWhatIsWrong) {
    const auto closed = SheetMetalEngine::MakeContourFlange(
        {LineOf(0, 0, 30, 0), LineOf(30, 0, 30, 30), LineOf(30, 30, 0, 0)}, {}, {});
    EXPECT_FALSE(closed.ok);
    const auto apart = SheetMetalEngine::MakeContourFlange({LineOf(0, 0, 30, 0), LineOf(40, 0, 50, 30)}, {}, {});
    EXPECT_FALSE(apart.ok);
    const auto tight = SheetMetalEngine::MakeContourFlange({LineOf(0, 0, 3, 0), LineOf(3, 0, 3, 30)}, {}, {});
    EXPECT_FALSE(tight.ok);
}

LineFoldSpec FoldAcross(const Shape& plate, double x) {
    LineFoldSpec spec;
    spec.face = FaceAt(plate, {50.0, 25.0, kT}, {0.0, 0.0, 1.0});
    spec.start = {x, 0.0, kT};
    spec.end = {x, 50.0, kT};
    return spec;
}

TEST(SheetMetalTest, FoldAtLineKeepsTheFlatSize) {
    const Shape plate = Plate();
    for (const bool down : {false, true}) {
        for (const bool otherSide : {false, true}) {
            LineFoldSpec spec = FoldAcross(plate, 60.0);
            spec.down = down;
            spec.otherSide = otherSide;
            const auto folded = SheetMetalEngine::FoldAtLine(plate, spec);
            ASSERT_TRUE(folded.ok) << folded.error;
            const auto flat = Unfold(folded.value.shape, spec.kFactor);
            ASSERT_TRUE(flat.ok) << flat.error;
            EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), 100.0, 1.0e-3);
            EXPECT_NEAR(std::min(flat.value.lengthMm, flat.value.widthMm), 50.0, 1.0e-3);
            const auto box = KernelAdapter::ComputeBoundingBox(folded.value.shape).value;
            EXPECT_EQ(box.min.z < -1.0, down);
            EXPECT_EQ(box.min.x < 1.0, otherSide); // Left of the line, which runs along +Y, is -X
        }
    }
}

TEST(SheetMetalTest, FoldAtLineBendsAHoleWithIt) {
    const Shape plate = WithHole(Plate(), {60.0, 25.0, 0.0}, {0.0, 0.0, 1.0}, 12.0);
    const LineFoldSpec spec = FoldAcross(plate, 60.0);
    const auto folded = SheetMetalEngine::FoldAtLine(plate, spec);
    ASSERT_TRUE(folded.ok) << folded.error;
    EXPECT_TRUE(KernelAdapter::Validate(folded.value.shape).isValid);
    const auto flat = Unfold(folded.value.shape, spec.kFactor);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(flat.value.areaMm2, 5000.0 - std::numbers::pi * 36.0, 1.0);
}

TEST(SheetMetalTest, FoldAtLineRemembersTheFaces) {
    const Shape plate = Plate();
    const LineFoldSpec spec = FoldAcross(plate, 60.0);
    const auto folded = SheetMetalEngine::FoldAtLine(plate, spec);
    ASSERT_TRUE(folded.ok) << folded.error;
    const auto& top = folded.value.history.faces[static_cast<std::size_t>(spec.face)];
    EXPECT_EQ(top.size(), 2U); // On both sides of the bend
}

TEST(SheetMetalTest, FoldAtLineExplainsWhatIsWrong) {
    const Shape plate = Plate();
    EXPECT_FALSE(SheetMetalEngine::FoldAtLine(plate, FoldAcross(plate, 150.0)).ok);
    EXPECT_FALSE(SheetMetalEngine::FoldAtLine(plate, FoldAcross(plate, 99.0)).ok);
    const Shape flanged = WithFlange(Plate(), {{50.0, 0.0, kT}});
    EXPECT_FALSE(SheetMetalEngine::FoldAtLine(flanged, FoldAcross(flanged, 60.0)).ok);
}

TEST(SheetMetalTest, RipOpensATube) {
    const Shape tube = KernelAdapter::Boolean(KernelAdapter::MakeCylinder(20.0, 60.0).value,
                                              KernelAdapter::MakeCylinder(18.0, 60.0).value, BooleanOp::Cut)
                           .value;
    EXPECT_FALSE(Unfold(tube).ok);
    RipSpec spec;
    spec.plane = {{30.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    spec.lines = {LineOf(0.0, 0.0, 0.0, 60.0)};
    spec.gapMm = 1.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(tube)) {
        if (face.surfaceType == spark3d::kernel::FaceSurfaceType::Cylinder) {
            spec.face = face.index;
        }
    }
    const auto tool = SheetMetalEngine::RipTool(tube, spec);
    ASSERT_TRUE(tool.ok) << tool.error;
    const auto open = KernelAdapter::Boolean(tube, tool.value, BooleanOp::Cut);
    ASSERT_TRUE(open.ok) << open.error;
    const auto flat = Unfold(open.value, 0.5);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), 38.0 * std::numbers::pi - 1.0, 0.05);
}

TEST(SheetMetalTest, RipCutsOnlyTheWallBehindTheFace) {
    const Shape part = WithFlange(Plate(), {{100.0, 25.0, kT}});
    RipSpec spec;
    spec.face = FaceAt(part, {50.0, 25.0, kT}, {0.0, 0.0, 1.0});
    spec.lines = {LineOf(50.0, 0.0, 50.0, 20.0)};
    spec.gapMm = 1.0;
    const auto tool = SheetMetalEngine::RipTool(part, spec);
    ASSERT_TRUE(tool.ok) << tool.error;
    const auto cut = KernelAdapter::Boolean(part, tool.value, BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_NEAR(Volume(part) - Volume(cut.value), 1.0 * 20.5 * kT, 1.0e-3);
}

TEST(SheetMetalTest, CornersCloseInEveryWay) {
    // Two flanges that stop at the corner of the plate, at x = 100 and y = 0
    const Shape plate = Plate();
    const Shape one = WithFlange(plate, {{100.0, 25.0, kT}});
    const Shape part = WithFlange(one, {{50.0, 0.0, kT}});
    for (const CornerKind kind : {CornerKind::Miter, CornerKind::FirstOverSecond, CornerKind::SecondOverFirst}) {
        CornerSpec spec;
        spec.kind = kind;
        spec.firstFace = FaceAt(part, {103.0, 0.0, 14.0}, {0.0, -1.0, 0.0});
        spec.secondFace = FaceAt(part, {100.0, -3.0, 14.0}, {1.0, 0.0, 0.0});
        const auto fold = SheetMetalEngine::CloseCorner(part, spec);
        ASSERT_TRUE(fold.ok) << fold.error;
        const Shape closed = Apply(part, fold.value);
        const auto flat = Unfold(closed, 0.44);
        ASSERT_TRUE(flat.ok) << flat.error;
        EXPECT_EQ(flat.value.bends.size(), 2U);
        EXPECT_GT(Volume(closed), Volume(part) + 100.0);
        const auto box = KernelAdapter::ComputeBoundingBox(closed).value;
        EXPECT_NEAR(box.SizeX(), 104.0, 1.0e-3);
        EXPECT_NEAR(box.SizeY(), 54.0, 1.0e-3);
    }
}

TEST(SheetMetalTest, ConvertedBoxUnfoldsToACross) {
    const Shape box = KernelAdapter::MakeBox(80.0, 60.0, 30.0).value;
    for (const bool outwards : {false, true}) {
        ConvertSpec spec;
        spec.baseFace = FaceAt(box, {40.0, 30.0, 0.0}, {0.0, 0.0, -1.0});
        spec.outwards = outwards;
        spec.bendEdges = {EdgeAt(box, {40.0, 0.0, 0.0}), EdgeAt(box, {40.0, 60.0, 0.0}), EdgeAt(box, {0.0, 30.0, 0.0}),
                          EdgeAt(box, {80.0, 30.0, 0.0})};
        const auto sheet = SheetMetalEngine::ConvertSolid(box, spec);
        ASSERT_TRUE(sheet.ok) << sheet.error;
        const double grown = outwards ? 2.0 * kT : 0.0;
        EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(sheet.value.shape).value.SizeX(), 80.0 + grown, 1.0e-3);
        const auto flat = Unfold(sheet.value.shape, 0.44);
        ASSERT_TRUE(flat.ok) << flat.error;
        EXPECT_EQ(flat.value.bends.size(), 4U);
        const double allowance = std::numbers::pi / 2.0 * (2.0 + 0.44 * 2.0);
        const double setback = outwards ? 2.0 : 4.0;
        EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm),
                    80.0 - 2.0 * setback + 2.0 * (allowance + 30.0 - setback), 1.0e-2);
    }
}

TEST(SheetMetalTest, ConvertChoosesTheBendsOfAClosedSolid) {
    const Shape box = KernelAdapter::MakeBox(80.0, 60.0, 30.0).value;
    ConvertSpec spec;
    spec.baseFace = FaceAt(box, {40.0, 30.0, 0.0}, {0.0, 0.0, -1.0});
    const auto sheet = SheetMetalEngine::ConvertSolid(box, spec);
    ASSERT_TRUE(sheet.ok) << sheet.error;
    const auto flat = Unfold(sheet.value.shape, 0.44);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 5U);
}

TEST(SheetMetalTest, ConvertBendsBothWaysAndKeepsHoles) {
    // A step: the edge at the foot of the upper block is an inner corner.
    const Shape step = KernelAdapter::Boolean(
                           KernelAdapter::MakeBox(80.0, 40.0, 40.0).value,
                           spark3d::kernel::TranslateShape(KernelAdapter::MakeBox(40.0, 40.0, 20.0).value, {40.0, 0.0, 20.0})
                               .value,
                           BooleanOp::Cut)
                           .value;
    const Shape solid = WithHole(step, {60.0, 20.0, 20.0}, {0.0, 0.0, 1.0}, 10.0);
    ConvertSpec spec;
    spec.baseFace = FaceAt(solid, {60.0, 20.0, 20.0}, {0.0, 0.0, 1.0});
    spec.bendEdges = {EdgeAt(solid, {40.0, 20.0, 20.0}), EdgeAt(solid, {40.0, 20.0, 40.0}),
                      EdgeAt(solid, {80.0, 20.0, 20.0})};
    const auto sheet = SheetMetalEngine::ConvertSolid(solid, spec);
    ASSERT_TRUE(sheet.ok) << sheet.error;
    const auto flat = Unfold(sheet.value.shape, 0.44);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 3U);
    const auto up = std::count_if(flat.value.bends.begin(), flat.value.bends.end(), [](const FlatBend& b) { return b.up; });
    EXPECT_TRUE(up == 1 || up == 2); // Not all to the same side
    EXPECT_EQ(CountCurves(flat.value, SketchCurveKind::Circle), 1);
}

} // namespace
