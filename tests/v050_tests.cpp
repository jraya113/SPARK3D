#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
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

#ifdef SPARK3D_DWG2DXF_EXECUTABLE
TEST(V050SheetMetalTest, FlatPatternPassesThroughTheLibdxfrwHelper) {
    SheetMetalRule rule;
    FlangeSpec flange;
    const auto pattern = SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {flange}, rule);
    ASSERT_TRUE(pattern.ok) << pattern.error;

    // Twice, because the helper asks before it replaces a file unless it is told not to.
    const auto dxfPath = TempDir("sm_helper") / "flat_pattern.dxf";
    for (int run = 0; run < 2; ++run) {
        const auto exported = SheetMetalEngine::ExportFlatPatternDxfViaHelper(
            pattern.value, dxfPath, SPARK3D_DWG2DXF_EXECUTABLE);
        ASSERT_TRUE(exported.ok) << exported.error;
    }
    EXPECT_NE(ReadAllText(dxfPath).find("OUTLINE"), std::string::npos);
}

TEST(V050DrawingTest, Dwg2DxfHelperConvertsADrawing) {
    const auto dir = TempDir("dwg2dxf");
    const auto input = dir / "line.dxf"; // dwg2dxf reads DXF as well as DWG
    const auto output = dir / "converted.dxf";
    std::ofstream(input) << "0\nSECTION\n2\nENTITIES\n0\nLINE\n8\n0\n"
                            "10\n0.0\n20\n0.0\n30\n0.0\n11\n10.0\n21\n5.0\n31\n0.0\n0\nENDSEC\n0\nEOF\n";
    std::filesystem::remove(output);

    const auto converted = IoPipeline::ConvertDwgToDxfOutOfProcess(input, output, SPARK3D_DWG2DXF_EXECUTABLE);
    ASSERT_TRUE(converted.ok) << converted.error;
    EXPECT_NE(ReadAllText(output).find("LINE"), std::string::npos);

    // Names that no single Windows code page can hold.
    const auto foreignInput = dir / std::filesystem::path(u"Geh\u00E4use \u90E8\u54C1.dxf");
    const auto foreignOutput = dir / std::filesystem::path(u"\u90E8\u54C1 Geh\u00E4use.dxf");
    std::filesystem::copy_file(input, foreignInput, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(foreignOutput);
    const auto foreign =
        IoPipeline::ConvertDwgToDxfOutOfProcess(foreignInput, foreignOutput, SPARK3D_DWG2DXF_EXECUTABLE);
    ASSERT_TRUE(foreign.ok) << foreign.error;
    EXPECT_NE(ReadAllText(foreignOutput).find("LINE"), std::string::npos);
}

TEST(V050DrawingTest, DamagedDwgIsAnErrorAndLeavesTheOutputAlone) {
    const auto dir = TempDir("dwg_damaged");
    const auto input = dir / "damaged.dwg";
    const auto output = dir / "converted.dxf";
    std::ofstream(input) << "AC1015 this is not a drawing";
    std::ofstream(output) << "earlier";

    // libdxfrw reads this file forever, so only the time limit ends it.
    const auto converted = IoPipeline::ConvertDwgToDxfOutOfProcess(
        input, output, SPARK3D_DWG2DXF_EXECUTABLE, std::chrono::seconds(2));
    EXPECT_FALSE(converted.ok);
    EXPECT_FALSE(converted.error.empty());
    EXPECT_EQ(ReadAllText(output), "earlier");
}
#endif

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

/// One sheet with a 60 x 20 mm front view of a box that has a step at its top right corner.
DrawingDocument MakeSteppedDrawing() {
    const auto base = KernelAdapter::MakeBox(60.0, 40.0, 10.0);
    const auto step = KernelAdapter::MakeBox(20.0, 40.0, 10.0, {40.0, 0.0, 10.0});
    const auto part = KernelAdapter::Boolean(base.value, step.value, spark3d::kernel::BooleanOp::Fuse);
    EXPECT_TRUE(part.ok) << part.error;

    DrawingView front;
    front.id = "v_front";
    front.sheetPosition = {80.0, 140.0};
    front.dimensions = {{"d_w", DimensionType::LinearHorizontal, "bbox_width", {}, {}, {}, 0.0, "mm", ""}};

    DrawingView detail;
    detail.id = "v_detail";
    detail.type = DrawingViewType::Detail;
    detail.parentViewId = "v_front";
    detail.detailCenter = {30.0, 10.0};
    detail.detailRadius = 100.0; // the whole parent view
    detail.scale = 2.0;
    detail.sheetPosition = {200.0, 140.0};
    detail.dimensions = front.dimensions;

    DrawingSheet sheet;
    sheet.id = "sheet_1";
    sheet.views = {front, detail};
    DrawingDocument doc;
    doc.sheets = {sheet};
    EXPECT_TRUE(IoPipeline::UpdateDrawingDocument(doc, part.value).ok);
    return doc;
}

struct Extents {
    double minX = 1.0e9, minY = 1.0e9, maxX = -1.0e9, maxY = -1.0e9;
    void Add(double x, double y) {
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, x);
        maxY = std::max(maxY, y);
    }
};

TEST(V050DrawingTest, PdfSheetsPrintAtTrueScale) {
    auto doc = MakeSteppedDrawing();
    doc.sheets[0].views.resize(1);
    doc.sheets[0].widthMm = 297.0; // A4 landscape: the page must follow the sheet, not stay A3
    doc.sheets[0].heightMm = 210.0;
    const auto path = TempDir("scale") / "sheet.pdf";
    ASSERT_TRUE(IoPipeline::ExportMultiSheetPdf2D(doc, path).ok);

    constexpr double kPointsPerMm = 72.0 / 25.4;
    const std::string pdf = ReadAllText(path);
    const auto box = pdf.find("/MediaBox");
    ASSERT_NE(box, std::string::npos);
    std::istringstream mediaBox(pdf.substr(pdf.find('[', box) + 1));
    double x0 = 0, y0 = 0, w = 0, h = 0;
    ASSERT_TRUE(mediaBox >> x0 >> y0 >> w >> h);
    EXPECT_NEAR(w, 297.0 * kPointsPerMm, 0.01);
    EXPECT_NEAR(h, 210.0 * kPointsPerMm, 0.01);

    // Page content is written uncompressed as "x y m" and "x y l" lines.
    Extents drawn;
    std::istringstream lines(pdf);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream iss(line);
        double x = 0, y = 0;
        std::string op;
        if (iss >> x >> y >> op && (op == "m" || op == "l")) {
            drawn.Add(x, y);
        }
    }
    EXPECT_NEAR(drawn.maxX - drawn.minX, 60.0 * kPointsPerMm, 0.01);
    EXPECT_NEAR(drawn.maxY - drawn.minY, 20.0 * kPointsPerMm, 0.01);
    EXPECT_NEAR(drawn.minX, 80.0 * kPointsPerMm, 0.01);
    EXPECT_NEAR(drawn.minY, 140.0 * kPointsPerMm, 0.01);

    doc.sheets[0].widthMm = 0.0;
    EXPECT_FALSE(IoPipeline::ExportMultiSheetPdf2D(doc, path).ok);
}

TEST(V050DrawingTest, SvgSheetIsUprightAndSized) {
    auto doc = MakeSteppedDrawing();
    doc.sheets[0].titleBlock.title = "Plate <1> & \"2\"";
    const auto path = TempDir("scale") / "sheet.svg";
    ASSERT_TRUE(IoPipeline::ExportDrawingSheetSvg(doc.sheets[0], path).ok);
    const std::string svg = ReadAllText(path);
    EXPECT_NE(svg.find("width=\"420mm\" height=\"297mm\""), std::string::npos);
    EXPECT_NE(svg.find("Plate &lt;1&gt; &amp; &quot;2&quot;"), std::string::npos);
    // 140 mm above the bottom of a 297 mm sheet is 157 mm below its top.
    EXPECT_NE(svg.find("translate(80,157) scale(1)"), std::string::npos);
    EXPECT_NE(svg.find("translate(200,157) scale(1)"), std::string::npos) << "detail views are already magnified";

    // The step sits at the top right of the part, so only x >= 40 may reach y = -20.
    const auto shapes = IoPipeline::ImportSvg(path);
    ASSERT_TRUE(shapes.ok) << shapes.error;
    Extents top;
    Extents all;
    for (const auto& poly : doc.sheets[0].views[0].geometry.visibleSharp) {
        for (const auto& pt : poly.points) all.Add(pt.u, pt.v);
    }
    EXPECT_NEAR(all.maxY, 20.0, 1.0e-6);
    for (std::size_t i = 0; i < doc.sheets[0].views[0].geometry.visibleSharp.size(); ++i) {
        for (const auto& pt : shapes.value.polylines.at(i).points) {
            EXPECT_LE(pt.v, 1.0e-6);
            if (pt.v < -15.0) top.Add(pt.u, pt.v);
        }
    }
    EXPECT_NEAR(top.minY, -20.0, 1.0e-6);
    EXPECT_NEAR(top.minX, 40.0, 1.0e-6);
}

TEST(V050DrawingTest, DetailViewsStateTheRealSize) {
    const auto doc = MakeSteppedDrawing();
    const auto& detail = doc.sheets[0].views[1];
    EXPECT_NEAR(detail.geometry.maxPt.u - detail.geometry.minPt.u, 120.0, 1.0e-6);
    EXPECT_NEAR(detail.dimensions[0].value, 60.0, 1.0e-6);
}

TEST(V050DrawingTest, DxfExportsStateMillimetres) {
    const auto doc = MakeSteppedDrawing();
    const auto dir = TempDir("scale");
    ASSERT_TRUE(IoPipeline::ExportDrawingSheetDxf(doc.sheets[0], dir / "sheet.dxf").ok);
    ASSERT_TRUE(IoPipeline::ExportDrawingDxf(doc.sheets[0].views[0].geometry, dir / "view.dxf").ok);
    const auto flat = SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {});
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_TRUE(SheetMetalEngine::ExportFlatPatternDxf(flat.value, dir / "flat.dxf").ok);
    for (const char* name : {"sheet.dxf", "view.dxf", "flat.dxf"}) {
        const std::string dxf = ReadAllText(dir / name);
        const auto units = dxf.find("9\n$INSUNITS\n70\n4\n");
        ASSERT_NE(units, std::string::npos) << name;
        EXPECT_LT(units, dxf.find("ENTITIES")) << name;
        const auto lines = IoPipeline::ImportDxf(dir / name);
        ASSERT_TRUE(lines.ok) << name;
        EXPECT_FALSE(lines.value.segments.empty()) << name;
    }
}

} // namespace
