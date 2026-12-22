#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using spark3d::io::AssociativeDimension;
using spark3d::io::DimensionType;
using spark3d::io::DrawingDocument;
using spark3d::io::DrawingSheet;
using spark3d::io::DrawingView;
using spark3d::io::DrawingViewType;
using spark3d::io::IoPipeline;
using spark3d::io::OrthoView;
using spark3d::kernel::KernelAdapter;
using spark3d::sheetmetal::BendReliefType;
using spark3d::sheetmetal::FlangeSpec;
using spark3d::sheetmetal::SheetMetalEngine;
using spark3d::sheetmetal::SheetMetalRule;

namespace {

std::filesystem::path TempDir(const std::string& name) {
    const auto dir = std::filesystem::temp_directory_path() / "spark3d_v050_tests" / name;
    std::filesystem::create_directories(dir);
    return dir;
}

std::string ReadAllText(const std::filesystem::path& p) {
    std::ifstream ifs(p);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

TEST(V050SheetMetalTest, KFactorFlatPatternMatchesAnalyticalBendAllowance) {
    SheetMetalRule rule;
    rule.thicknessMm = 2.0;
    rule.bendRadiusMm = 3.0;
    rule.kFactor = 0.44;
    rule.reliefWidthMm = 2.0;
    rule.reliefDepthMm = 3.0;

    constexpr double kBaseLen = 100.0;
    constexpr double kBaseWidth = 50.0;
    constexpr double kFlangeLeg = 30.0;
    constexpr double kAngleDeg = 90.0;

    const double expectedBa = (kAngleDeg * std::numbers::pi / 180.0) *
                              (rule.bendRadiusMm + rule.kFactor * rule.thicknessMm);
    const double expectedOssb = std::tan((kAngleDeg * 0.5) * std::numbers::pi / 180.0) *
                                (rule.bendRadiusMm + rule.thicknessMm);
    const double expectedBd = 2.0 * expectedOssb - expectedBa;

    EXPECT_NEAR(SheetMetalEngine::ComputeBendAllowance(3.0, 2.0, 90.0, 0.44), expectedBa, 1.0e-9);
    EXPECT_NEAR(SheetMetalEngine::ComputeOutsideSetback(3.0, 2.0, 90.0), expectedOssb, 1.0e-9);
    EXPECT_NEAR(SheetMetalEngine::ComputeBendDeduction(3.0, 2.0, 90.0, 0.44), expectedBd, 1.0e-9);

    FlangeSpec flange;
    flange.id = "flange_1";
    flange.flangeLengthMm = kFlangeLeg;
    flange.bendAngleDeg = kAngleDeg;
    flange.reliefType = BendReliefType::Rectangular;
    flange.direction = "UP";

    auto fpRes = SheetMetalEngine::UnfoldFlatPattern(kBaseWidth, kBaseLen, {flange}, rule);
    ASSERT_TRUE(fpRes.ok) << fpRes.error;
    const double expectedDevLen = kBaseLen + expectedBa + (kFlangeLeg - expectedOssb);
    EXPECT_NEAR(fpRes.value.developedLengthMm, expectedDevLen, 1.0e-6);
    ASSERT_EQ(fpRes.value.bendTable.size(), 1U);
    EXPECT_NEAR(fpRes.value.bendTable[0].bendAllowanceMm, expectedBa, 1.0e-6);
    EXPECT_NEAR(fpRes.value.bendTable[0].bendDeductionMm, expectedBd, 1.0e-6);
    ASSERT_EQ(fpRes.value.bendLines.size(), 1U);

    // 3D base face, edge flange with relief, and hem produce valid B-Rep geometry.
    auto baseRes = SheetMetalEngine::MakeBaseFace(kBaseWidth, kBaseLen, rule);
    ASSERT_TRUE(baseRes.ok) << baseRes.error;
    EXPECT_TRUE(KernelAdapter::Validate(baseRes.value).isValid);

    auto flange3d = SheetMetalEngine::AddEdgeFlange(kBaseWidth, kBaseLen, flange, rule);
    ASSERT_TRUE(flange3d.ok) << flange3d.error;
    EXPECT_FALSE(flange3d.value.IsNull());

    auto hem3d = SheetMetalEngine::AddHem(kBaseWidth, kBaseLen, 12.0, 0.5, rule);
    ASSERT_TRUE(hem3d.ok) << hem3d.error;
    EXPECT_FALSE(hem3d.value.IsNull());

    // 1:1 DXF flat pattern export with bend-line layers.
    const auto dxfPath = TempDir("sm") / "flat_pattern.dxf";
    auto exp = SheetMetalEngine::ExportFlatPatternDxf(fpRes.value, dxfPath);
    ASSERT_TRUE(exp.ok) << exp.error;
    const std::string dxf = ReadAllText(dxfPath);
    EXPECT_NE(dxf.find("OUTLINE"), std::string::npos);
    EXPECT_NE(dxf.find("BEND_UP"), std::string::npos);
}

double PolygonArea(const std::vector<spark3d::kernel::Vec2>& points) {
    double twice = 0.0;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        twice += points[i].u * points[i + 1].v - points[i + 1].u * points[i].v;
    }
    return std::abs(twice) * 0.5;
}

TEST(V050SheetMetalTest, FlangeHeightMatchesRequestedLength) {
    SheetMetalRule rule; // t = 2, R = 2
    FlangeSpec flange;
    flange.flangeLengthMm = 25.0;
    const auto part = SheetMetalEngine::AddEdgeFlange(50.0, 100.0, flange, rule);
    ASSERT_TRUE(part.ok) << part.error;
    const auto box = KernelAdapter::ComputeBoundingBox(part.value);
    ASSERT_TRUE(box.ok);
    EXPECT_NEAR(box.value.SizeZ(), 25.0, 1.0e-3);
    EXPECT_NEAR(box.value.SizeX(), 104.0, 1.0e-3); // base + R + t
}

TEST(V050SheetMetalTest, FoldedVolumeMatchesFlatAreaTimesThickness) {
    // With K = 0.5 the neutral line is mid-thickness, so bending keeps the volume exactly.
    SheetMetalRule rule;
    rule.kFactor = 0.5;
    for (const double angle : {30.0, 90.0, 135.0, 180.0}) {
        for (const auto relief :
             {BendReliefType::None, BendReliefType::Rectangular, BendReliefType::Round}) {
            FlangeSpec flange;
            flange.flangeLengthMm = 25.0;
            flange.bendAngleDeg = angle;
            flange.isHem = angle >= 180.0;
            flange.hemGapMm = 3.0;
            flange.reliefType = relief;
            const auto part = SheetMetalEngine::AddEdgeFlange(50.0, 100.0, flange, rule);
            ASSERT_TRUE(part.ok) << part.error;
            const auto flat = SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {flange}, rule);
            ASSERT_TRUE(flat.ok) << flat.error;
            const auto report = KernelAdapter::Validate(part.value);
            EXPECT_TRUE(report.isValid) << report.message;
            EXPECT_EQ(report.solidCount, 1);
            const double flatVolume =
                PolygonArea(flat.value.outerContours.at(0).points) * rule.thicknessMm;
            // Round reliefs are drawn as short straight segments in the flat pattern.
            const double tolerance = relief == BendReliefType::Round ? 0.05 : 1.0e-3;
            EXPECT_NEAR(KernelAdapter::ComputeVolume(part.value).value, flatVolume, tolerance)
                << "angle " << angle;
        }
    }
}

TEST(V050SheetMetalTest, HemHasFiniteSetbackAndKeepsItsLeg) {
    SheetMetalRule rule;
    EXPECT_NEAR(SheetMetalEngine::ComputeOutsideSetback(2.0, 2.0, 180.0), 4.0, 1.0e-9);

    FlangeSpec hem;
    hem.id = "hem_1";
    hem.isHem = true;
    hem.hemGapMm = 3.0; // R = 1.5
    hem.flangeLengthMm = 12.0;
    hem.reliefType = BendReliefType::None;
    const auto flat = SheetMetalEngine::UnfoldFlatPattern(80.0, 120.0, {hem}, rule);
    ASSERT_TRUE(flat.ok) << flat.error;
    const double allowance = std::numbers::pi * (1.5 + 0.44 * 2.0);
    EXPECT_NEAR(flat.value.developedLengthMm, 120.0 + allowance + (12.0 - 3.5), 1.0e-9);
    ASSERT_EQ(flat.value.bendTable.size(), 1U);
    EXPECT_NEAR(flat.value.bendTable[0].bendDeductionMm, 2.0 * 3.5 - allowance, 1.0e-9);

    const auto part = SheetMetalEngine::AddHem(80.0, 120.0, 12.0, 3.0, rule);
    ASSERT_TRUE(part.ok) << part.error;
    const auto box = KernelAdapter::ComputeBoundingBox(part.value);
    EXPECT_NEAR(box.value.SizeX(), 123.5, 1.0e-3);
    EXPECT_NEAR(box.value.SizeZ(), 2.0 * 2.0 + 3.0, 1.0e-3);
}

TEST(V050SheetMetalTest, SharpBendWithZeroRadiusWorks) {
    SheetMetalRule rule;
    rule.kFactor = 0.5;
    FlangeSpec flange;
    flange.bendRadiusMm = 0.0;
    flange.reliefType = BendReliefType::None;
    const auto part = SheetMetalEngine::AddEdgeFlange(50.0, 100.0, flange, rule);
    ASSERT_TRUE(part.ok) << part.error;
    EXPECT_EQ(KernelAdapter::Validate(part.value).solidCount, 1);
    const auto flat = SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {flange}, rule);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(part.value).value,
                flat.value.developedLengthMm * 50.0 * rule.thicknessMm, 1.0e-3);
}

TEST(V050SheetMetalTest, FlangeShorterThanItsBendIsRejected) {
    SheetMetalRule rule;
    FlangeSpec flange;
    flange.flangeLengthMm = 3.0; // the bend alone needs 4 mm
    EXPECT_FALSE(SheetMetalEngine::AddEdgeFlange(50.0, 100.0, flange, rule).ok);
    const auto flat = SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {flange}, rule);
    EXPECT_FALSE(flat.ok);
    EXPECT_NE(flat.error.find("too short"), std::string::npos) << flat.error;
}

TEST(V050SurfacingTest, StitchSurfacesBuildsValidClosedSolidAndSurfaceOpsWork) {
    auto box = KernelAdapter::MakeBox(20.0, 20.0, 20.0);
    ASSERT_TRUE(box.ok);
    const auto facesInfo = KernelAdapter::EnumerateFaces(box.value);
    ASSERT_EQ(facesInfo.size(), 6U);

    std::vector<spark3d::kernel::Shape> faces;
    faces.reserve(facesInfo.size());
    for (int i = 0; i < static_cast<int>(facesInfo.size()); ++i) {
        auto f = KernelAdapter::GetFaceSubShape(box.value, i);
        ASSERT_TRUE(f.ok) << f.error;
        faces.push_back(f.value);
    }

    auto stitched = KernelAdapter::StitchSurfaces(faces, 1.0e-3, true);
    ASSERT_TRUE(stitched.ok) << stitched.error;
    const auto rep = KernelAdapter::Validate(stitched.value);
    EXPECT_TRUE(rep.isValid) << rep.message;
    EXPECT_EQ(rep.solidCount, 1);

    auto vol = KernelAdapter::ComputeVolume(stitched.value);
    ASSERT_TRUE(vol.ok) << vol.error;
    EXPECT_NEAR(vol.value, 8000.0, 1.0e-2);

    // Extend & Trim single face.
    auto ext = KernelAdapter::ExtendSurface(faces[0], 5.0);
    ASSERT_TRUE(ext.ok) << ext.error;
    EXPECT_FALSE(ext.value.IsNull());

    auto cutter = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    ASSERT_TRUE(cutter.ok);
    auto trimmed = KernelAdapter::TrimSurface(faces[0], cutter.value);
    ASSERT_TRUE(trimmed.ok) << trimmed.error;
    EXPECT_FALSE(trimmed.value.IsNull());
}

TEST(V050DrawingTest, Associative2DDrawingUpdatesDimensionsAfter3DModelEdit) {
    auto modelV1 = KernelAdapter::MakeBox(60.0, 40.0, 20.0);
    ASSERT_TRUE(modelV1.ok);

    DrawingDocument doc;
    doc.title = "Bracket Drawing";

    DrawingSheet s1;
    s1.id = "sheet_1";
    s1.name = "Ortho & Detail";
    s1.titleBlock.title = "Bracket";
    s1.titleBlock.partNumber = "BRK-050";
    s1.titleBlock.revision = "A";
    s1.titleBlock.material = "6061-T6";
    s1.titleBlock.totalSheets = 2;

    DrawingView front;
    front.id = "v_front";
    front.label = "FRONT";
    front.type = DrawingViewType::Orthographic;
    front.orthoView = OrthoView::Front;
    front.sheetPosition = {80.0, 140.0};
    AssociativeDimension wDim;
    wDim.id = "d_w";
    wDim.type = DimensionType::LinearHorizontal;
    wDim.binding = "bbox_width";
    AssociativeDimension hDim;
    hDim.id = "d_h";
    hDim.type = DimensionType::LinearVertical;
    hDim.binding = "bbox_height";
    front.dimensions = {wDim, hDim};

    DrawingView detail;
    detail.id = "v_detail";
    detail.label = "DETAIL A";
    detail.type = DrawingViewType::Detail;
    detail.parentViewId = "v_front";
    detail.detailCenter = {30.0, 10.0};
    detail.detailRadius = 25.0;
    detail.scale = 2.0;
    detail.sheetPosition = {260.0, 140.0};

    s1.views = {front, detail};

    DrawingSheet s2;
    s2.id = "sheet_2";
    s2.name = "Section A-A";
    s2.titleBlock = s1.titleBlock;
    s2.titleBlock.sheetNumber = 2;

    DrawingView sec;
    sec.id = "v_sec";
    sec.label = "SECTION A-A";
    sec.type = DrawingViewType::Section;
    sec.sectionPlane = {{0.0, 20.0, 0.0}, {0.0, 1.0, 0.0}};
    sec.sheetPosition = {120.0, 140.0};
    s2.views = {sec};

    doc.sheets = {s1, s2};

    ASSERT_TRUE(IoPipeline::UpdateDrawingDocument(doc, modelV1.value).ok);
    ASSERT_EQ(doc.sheets[0].views[0].centerlines.size(), 2U);
    EXPECT_NEAR(doc.sheets[0].views[0].dimensions[0].value, 60.0, 1.0e-2);
    EXPECT_NEAR(doc.sheets[0].views[0].dimensions[1].value, 20.0, 1.0e-2);

    // Edit 3D model and verify associative dimensions automatically update.
    auto modelV2 = KernelAdapter::MakeBox(100.0, 40.0, 35.0);
    ASSERT_TRUE(modelV2.ok);
    ASSERT_TRUE(IoPipeline::UpdateDrawingDocument(doc, modelV2.value).ok);
    EXPECT_NEAR(doc.sheets[0].views[0].dimensions[0].value, 100.0, 1.0e-2);
    EXPECT_NEAR(doc.sheets[0].views[0].dimensions[1].value, 35.0, 1.0e-2);
    EXPECT_NE(doc.sheets[0].views[0].dimensions[0].label.find("100.00"), std::string::npos);

    // Multi-page PDF, SVG, and DXF export.
    const auto dir = TempDir("dwg");
    const auto pdfPath = dir / "multi_sheet.pdf";
    const auto svgPath = dir / "sheet1.svg";
    const auto dxfPath = dir / "sheet1.dxf";
    ASSERT_TRUE(IoPipeline::ExportMultiSheetPdf2D(doc, pdfPath).ok);
    ASSERT_TRUE(IoPipeline::ExportDrawingSheetSvg(doc.sheets[0], svgPath).ok);
    ASSERT_TRUE(IoPipeline::ExportDrawingSheetDxf(doc.sheets[0], dxfPath).ok);
    EXPECT_GT(std::filesystem::file_size(pdfPath), 500U);
    EXPECT_NE(ReadAllText(svgPath).find("100.00 mm"), std::string::npos);
    EXPECT_NE(ReadAllText(dxfPath).find("CENTERLINE"), std::string::npos);
}

} // namespace
