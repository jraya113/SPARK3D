#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using spark3d::io::IoPipeline;
using spark3d::io::OrthoView;
using spark3d::kernel::KernelAdapter;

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

#ifdef SPARK3D_DWG2DXF_EXECUTABLE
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

TEST(V050DrawingTest, DxfExportsStateMillimetres) {
    const auto box = KernelAdapter::MakeBox(60.0, 40.0, 10.0);
    const auto view = IoPipeline::ProjectOrthographic(box.value, OrthoView::Front);
    ASSERT_TRUE(view.ok) << view.error;
    const auto dir = TempDir("scale");
    ASSERT_TRUE(IoPipeline::ExportDrawingDxf(view.value, dir / "view.dxf").ok);
    const std::string dxf = ReadAllText(dir / "view.dxf");
    const auto units = dxf.find("9\n$INSUNITS\n70\n4\n");
    ASSERT_NE(units, std::string::npos);
    EXPECT_LT(units, dxf.find("ENTITIES"));
    const auto lines = IoPipeline::ImportDxf(dir / "view.dxf");
    ASSERT_TRUE(lines.ok);
    EXPECT_FALSE(lines.value.segments.empty());
}

} // namespace
