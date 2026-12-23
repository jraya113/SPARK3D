// Lines from PDF files, and points from 3D scanners.
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/io/point_cloud.hpp"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;
using spark3d::io::IoPipeline;
using spark3d::io::PointCloudOptions;
using spark3d::io::ReadPointCloud;
using spark3d::kernel::SketchCurveKind;

class ScanAndPdfTest : public testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / ("spark3d_scan_" + std::string(testing::UnitTest::GetInstance()->current_test_info()->name()));
        fs::create_directories(folder);
    }
    void TearDown() override {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
    fs::path Write(const std::string& name, const std::string& text) const {
        const auto path = folder / name;
        std::ofstream(path, std::ios::binary) << text;
        return path;
    }
    /// A file with one page. `more` can hold objects from number 10 on.
    fs::path WritePage(const std::string& content, const std::string& more = {}, const std::string& page = {}) const {
        return Write("page.pdf", "%PDF-1.7\n1 0 obj\n<</Type/Catalog/Pages 2 0 R>>\nendobj\n"
                                 "2 0 obj <</Type/Pages/Kids[3 0 R]/Count 1/Resources<</XObject<</Fm 10 0 R>>/Properties<</L1 11 0 R>>>>>> endobj\n"
                                 "3 0 obj <</Type/Page/Parent 2 0 R/MediaBox[0 0 200 200]/Contents 4 0 R" + page + ">> endobj\n"
                                 "4 0 obj <</Length " + std::to_string(content.size()) + ">>\nstream\n" + content + "\nendstream\nendobj\n" + more +
                                 "trailer <</Root 1 0 R>>\n%%EOF\n");
    }

    fs::path folder;
};

TEST_F(ScanAndPdfTest, ReadsLinesOfAPage) {
    const auto read = IoPipeline::ImportPdf(WritePage("q 2 0 0 2 10 0 cm 0 0 m 5 0 l 5 .5 l h S Q 0 0 10 20 re S\n1 g 0 0 100 100 re f 0 g\n"
                                                      "(a \\( text) Tj 1 1 m 2 2 l n"));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.segments.size(), 7U); // The white area and the line that is not drawn do not count.
    EXPECT_NEAR(read.value.segments[0].start.u, 10.0, 1e-9);
    EXPECT_NEAR(read.value.segments[0].end.u, 20.0, 1e-9);
    EXPECT_NEAR(read.value.segments[1].end.v, 1.0, 1e-9);
    EXPECT_NEAR(read.value.millimetersPerUnit, 25.4 / 72.0, 1e-12);
    EXPECT_EQ(read.value.skipped.at("TEXT"), 1);
}

TEST_F(ScanAndPdfTest, FindsCirclesAgain) {
    // A circle of radius 10 around (50, 50) in four pieces, a quarter clockwise, and a free curve
    const auto read = IoPipeline::ImportPdf(WritePage(
        "60 50 m 60 55.52285 55.52285 60 50 60 c 44.47715 60 40 55.52285 40 50 c 40 44.47715 44.47715 40 50 40 c 55.52285 40 60 44.47715 60 50 c h S\n"
        "0 10 m 5.52285 10 10 5.52285 10 0 c S 0 0 m 0 30 40 -20 50 0 c S"));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.curves.size(), 3U);
    const auto& circle = read.value.curves[0].curve;
    EXPECT_EQ(circle.kind, SketchCurveKind::Circle);
    EXPECT_NEAR(circle.radius, 10.0, 1e-3);
    EXPECT_NEAR(circle.points[0].u, 50.0, 1e-3);
    const auto& arc = read.value.curves[1].curve;
    ASSERT_EQ(arc.kind, SketchCurveKind::Arc); // Counterclockwise, so it starts where the line ended.
    EXPECT_NEAR(arc.points[1].u, 10.0, 1e-3);
    EXPECT_NEAR(arc.points[2].v, 10.0, 1e-3);
    EXPECT_EQ(read.value.curves[2].curve.kind, SketchCurveKind::ControlSpline);
}

TEST_F(ScanAndPdfTest, ReadsLayersPartsAndTurnedPages) {
    const std::string form = "0 0 m 1 0 l S";
    const auto read = IoPipeline::ImportPdf(
        WritePage("/OC /L1 BDC /Fm Do EMC 0 0 m 0 7 l S",
                  "10 0 obj <</Type/XObject/Subtype/Form/Matrix[3 0 0 3 0 0]/Length " + std::to_string(form.size()) + ">> stream\n" + form +
                      "\nendstream endobj\n11 0 obj <</Type/OCG/Name(Walls)>> endobj\n",
                  "/Rotate 90"));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.segments.size(), 2U);
    EXPECT_EQ(read.value.segments[0].layer, "Walls");
    EXPECT_NEAR(read.value.segments[0].end.v, -3.0, 1e-9); // A quarter turn clockwise
    EXPECT_EQ(read.value.segments[1].layer, "");
    EXPECT_NEAR(read.value.segments[1].end.u, 7.0, 1e-9);
}

TEST_F(ScanAndPdfTest, ReadsWhatSpark3dWrites) {
    spark3d::io::Drawing2D drawing;
    drawing.visibleSharp.push_back({{{0, 0}, {40, 0}, {40, 30}}, false});
    drawing.minPt = {0, 0};
    drawing.maxPt = {40, 30};
    const auto path = folder / "own.pdf";
    const auto written = IoPipeline::ExportDrawingPdf2D(drawing, path, "Own");
    ASSERT_TRUE(written) << written.error;
    EXPECT_EQ(IoPipeline::CountPdfPages(path).value, 1);
    const auto read = IoPipeline::ImportPdf(path);
    ASSERT_TRUE(read) << read.error;
    EXPECT_GE(read.value.segments.size(), 2U);
}

TEST_F(ScanAndPdfTest, RefusesWhatItCannotRead) {
    EXPECT_FALSE(IoPipeline::ImportPdf(folder / "missing.pdf"));
    EXPECT_FALSE(IoPipeline::ImportPdf(Write("no.pdf", "hello")));
    EXPECT_FALSE(IoPipeline::ImportPdf(WritePage("0 0 m 1 1 l S"), 2));
    const auto locked = IoPipeline::ImportPdf(Write("locked.pdf", "%PDF-1.4\ntrailer <</Encrypt 5 0 R/Root 1 0 R>>"));
    EXPECT_NE(locked.error.find("password"), std::string::npos);
    // A drawing that contains itself, brackets without an end, and a page that is its own parent
    const auto loop = IoPipeline::ImportPdf(WritePage("/Fm Do", "10 0 obj <</Subtype/Form/Length 6>> stream\n/Fm Do\nendstream endobj\n"));
    EXPECT_FALSE(loop);
    EXPECT_FALSE(IoPipeline::ImportPdf(Write("deep.pdf", "%PDF-1.4\n1 0 obj " + std::string(200000, '['))));
    EXPECT_FALSE(IoPipeline::ImportPdf(Write("open.pdf", "%PDF-1.4\n1 0 obj <</Name <41")));
    EXPECT_FALSE(IoPipeline::ImportPdf(Write("circle.pdf", "%PDF-1.4\n1 0 obj <</Type/Catalog/Pages 2 0 R>> endobj 2 0 obj <</Kids[2 0 R]>> endobj")));
    // Any place where the file is cut off
    const auto whole = WritePage("0 0 m 1 1 l S");
    std::ifstream in(whole, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    for (std::size_t size = 0; size < text.size(); size += 7) {
        static_cast<void>(IoPipeline::ImportPdf(Write("cut.pdf", text.substr(0, size))));
    }
}

TEST_F(ScanAndPdfTest, ReadsPointsFromText) {
    const auto read = ReadPointCloud(Write("a.xyz", "x y z r g b\n1 2 3 255 0 10\r\n1.5;2;3;0;0;0\n\n# remark\n2,2,3,1,2,3"));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.points.size(), 3U);
    EXPECT_NEAR(read.value.origin.x + read.value.points[1][0], 1500.0, 1e-3);
    EXPECT_EQ(read.value.colors[0][0], 255);
    EXPECT_NEAR(read.value.bounds.max.x, 2000.0, 1e-3);

    // The brightness comes before the color here.
    const auto pts = ReadPointCloud(Write("b.pts", "2\n0 0 0 -1200 10 20 30\n1 1 1 5 40 50 60\n"));
    ASSERT_TRUE(pts) << pts.error;
    ASSERT_EQ(pts.value.points.size(), 2U);
    EXPECT_EQ(pts.value.colors[1][2], 60);

    const auto normals = ReadPointCloud(Write("c.xyz", "0 0 0 0.5 0.5 0.7\n"));
    ASSERT_TRUE(normals);
    EXPECT_TRUE(normals.value.colors.empty());

    // Moved by the place of the scanner. The first point is a miss.
    const auto ptx = ReadPointCloud(Write("d.ptx", "1\n2\n0 0 0\n1 0 0\n0 1 0\n0 0 1\n1 0 0 0\n0 1 0 0\n0 0 1 0\n10 0 0 1\n0 0 0 0\n1 2 3 0.5\n"));
    ASSERT_TRUE(ptx) << ptx.error;
    ASSERT_EQ(ptx.value.points.size(), 1U);
    EXPECT_NEAR(ptx.value.bounds.min.x, 11000.0, 1e-3);
}

TEST_F(ScanAndPdfTest, KeepsPointsEvenlyWhenThereAreTooMany) {
    std::string text;
    for (int i = 0; i < 10000; ++i) {
        text += std::to_string(i) + " 0 0\n";
    }
    PointCloudOptions options;
    options.unit = 1.0;
    options.mostPoints = 1000;
    const auto read = ReadPointCloud(Write("many.xyz", text), options);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.pointsInFile, 10000U);
    EXPECT_LE(read.value.points.size(), 1000U);
    EXPECT_GE(read.value.points.size(), 500U);
    const float step = read.value.points[1][0] - read.value.points[0][0];
    for (std::size_t i = 1; i < read.value.points.size(); ++i) {
        ASSERT_EQ(read.value.points[i][0] - read.value.points[i - 1][0], step);
    }
    EXPECT_FALSE(ReadPointCloud(folder / "many.xyz", options, [](double) { return false; }));
}

template <class Number>
void Put(std::string& out, std::size_t at, Number value) {
    static_assert(std::endian::native == std::endian::little);
    out.resize(std::max(out.size(), at + sizeof(Number)));
    std::memcpy(out.data() + at, &value, sizeof(Number));
}

TEST_F(ScanAndPdfTest, ReadsBinaryPoints) {
    std::string ply = "ply\nformat binary_little_endian 1.0\nelement vertex 2\nproperty double x\nproperty float y\nproperty float z\n"
                      "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n";
    for (const double x : {500000.25, 500001.25}) { // Far away, as on a map
        const auto at = ply.size();
        Put(ply, at, x);
        Put(ply, at + 8, 1.0F);
        Put(ply, at + 12, 2.0F);
        ply += "\x01\x02\x03";
    }
    const auto read = ReadPointCloud(Write("a.ply", ply));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.points.size(), 2U);
    EXPECT_NEAR(static_cast<double>(read.value.points[1][0] - read.value.points[0][0]), 1000.0, 1e-3);
    EXPECT_EQ(read.value.colors[1][2], 3);
    EXPECT_FALSE(ReadPointCloud(Write("cut.ply", ply.substr(0, ply.size() - 1))));

    std::string las(227, '\0');
    las.replace(0, 4, "LASF");
    Put(las, 94, static_cast<std::uint16_t>(227));
    Put(las, 96, static_cast<std::uint32_t>(227));
    Put(las, 104, static_cast<std::uint8_t>(2));
    Put(las, 105, static_cast<std::uint16_t>(26));
    Put(las, 107, static_cast<std::uint32_t>(1));
    for (const std::size_t at : {131U, 139U, 147U}) {
        Put(las, at, 0.01);
    }
    Put(las, 155, 100.0);
    las.resize(227 + 26);
    Put(las, 227, static_cast<std::int32_t>(250));
    Put(las, 227 + 20, static_cast<std::uint16_t>(65535));
    const auto map = ReadPointCloud(Write("a.las", las));
    ASSERT_TRUE(map) << map.error;
    EXPECT_NEAR(map.value.bounds.min.x, 102500.0, 1e-2);
    EXPECT_EQ(map.value.colors[0][0], 255);
    Put(las, 104, static_cast<std::uint8_t>(2 | 0x80));
    EXPECT_NE(ReadPointCloud(Write("b.las", las)).error.find("LAZ"), std::string::npos);
    EXPECT_FALSE(ReadPointCloud(Write("c.las", "LASF")));
    EXPECT_FALSE(ReadPointCloud(Write("c.xyz", std::string(100000, 'a'))));
}

} // namespace
