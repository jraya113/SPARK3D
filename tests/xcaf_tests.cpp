#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <XCAFApp_Application.hxx>

#include <gtest/gtest.h>

#include <filesystem>
#include <utility>

namespace {

using spark3d::assembly::AssemblyEngine;
using spark3d::io::AssemblyDocument;
using spark3d::io::IoPipeline;
using spark3d::kernel::KernelAdapter;

/// Moves into an empty folder, so that a bare filename can be written, and back afterwards.
class WorkingFolder {
public:
    WorkingFolder()
        : previous_(std::filesystem::current_path()),
          folder_(std::filesystem::temp_directory_path() / "spark3d_xcaf_tests" /
                  ::testing::UnitTest::GetInstance()->current_test_info()->name()) {
        std::filesystem::remove_all(folder_);
        std::filesystem::create_directories(folder_);
        std::filesystem::current_path(folder_);
    }
    ~WorkingFolder() {
        std::error_code ec;
        std::filesystem::current_path(previous_, ec);
        std::filesystem::remove_all(folder_, ec);
    }
    WorkingFolder(const WorkingFolder&) = delete;
    WorkingFolder& operator=(const WorkingFolder&) = delete;

private:
    std::filesystem::path previous_;
    std::filesystem::path folder_;
};

int OpenDocuments() {
    return XCAFApp_Application::GetApplication()->NbDocuments();
}

AssemblyDocument BoxDocument() {
    AssemblyDocument doc;
    doc.roots.push_back({"Box", KernelAdapter::MakeBox(10.0, 20.0, 30.0).value, {}, false, {}, {}});
    return doc;
}

TEST(XcafTest, ImportsExportsAndAssembliesCloseTheirDocuments) {
    const WorkingFolder folder;
    const int before = OpenDocuments();
    const auto doc = BoxDocument();
    ASSERT_TRUE(IoPipeline::ExportStep(doc, "part.step").ok);
    ASSERT_TRUE(IoPipeline::ImportStep("part.step").ok);
    ASSERT_TRUE(IoPipeline::ExportIges(doc, "part.igs").ok);
    ASSERT_TRUE(IoPipeline::ImportIges("part.igs").ok);
    EXPECT_FALSE(IoPipeline::ImportStep("part.igs").ok); // the failure path must close it too
    EXPECT_EQ(OpenDocuments(), before);
    {
        AssemblyEngine first;
        ASSERT_TRUE(first.RegisterPrototype("P1", "Box", doc.roots[0].shape, "Steel", 7850.0).ok);
        ASSERT_TRUE(first.PlaceInstance("i1", "P1", {}, true, "").ok);
        EXPECT_EQ(OpenDocuments(), before + 1);
        const AssemblyEngine second = std::move(first);
        EXPECT_EQ(OpenDocuments(), before + 1);
        EXPECT_EQ(second.InstanceCount(), 1U);
    }
    EXPECT_EQ(OpenDocuments(), before);
}

TEST(XcafTest, EveryExporterAcceptsABareFilename) {
    const WorkingFolder folder;
    const auto doc = BoxDocument();
    const auto& box = doc.roots[0].shape;
    const auto view = IoPipeline::ProjectOrthographic(box, spark3d::io::OrthoView::Front);
    ASSERT_TRUE(view.ok) << view.error;
    spark3d::io::DrawingDocument drawing;
    drawing.sheets.resize(1);

    EXPECT_TRUE(IoPipeline::ExportStep(doc, "a.step").ok);
    EXPECT_TRUE(IoPipeline::ExportIges(doc, "a.igs").ok);
    EXPECT_TRUE(IoPipeline::ExportBrep(box, "a.brep").ok);
    EXPECT_TRUE(IoPipeline::ExportStl(box, "a.stl").ok);
    EXPECT_TRUE(IoPipeline::ExportObj(box, "a.obj").ok);
    EXPECT_TRUE(IoPipeline::ExportPly(box, "a.ply").ok);
    EXPECT_TRUE(IoPipeline::ExportGltf(doc, "a.glb").ok);
    EXPECT_TRUE(IoPipeline::Export3mf(doc, "a.3mf").ok);
    EXPECT_TRUE(IoPipeline::Export3dPdf(doc, "a3d.pdf").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingSvg(view.value, "a.svg").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingPdf2D(view.value, "a.pdf").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingDxf(view.value, "a.dxf").ok);
    EXPECT_TRUE(IoPipeline::ExportMultiSheetPdf2D(drawing, "sheets.pdf").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingSheetSvg(drawing.sheets[0], "sheet.svg").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingSheetDxf(drawing.sheets[0], "sheet.dxf").ok);
}

TEST(XcafTest, NonEnglishFileNamesRoundTrip) {
    const WorkingFolder folder;
    const auto doc = BoxDocument();
    const auto& box = doc.roots[0].shape;
    const auto name = [](const char* extension) {
        std::filesystem::path p(u"Geh\u00E4use \u90E8\u54C1");
        p += extension;
        return p;
    };
    ASSERT_TRUE(IoPipeline::ExportStep(doc, name(".step")).ok);
    ASSERT_TRUE(IoPipeline::ExportIges(doc, name(".igs")).ok);
    ASSERT_TRUE(IoPipeline::ExportStl(box, name(".stl")).ok);
    ASSERT_TRUE(IoPipeline::Export3mf(doc, name(".3mf")).ok);
    ASSERT_TRUE(IoPipeline::Export3dPdf(doc, name(".pdf")).ok);
    for (const char* extension : {".step", ".igs", ".stl", ".3mf", ".pdf"}) {
        EXPECT_TRUE(std::filesystem::exists(name(extension))) << extension;
    }
    EXPECT_TRUE(IoPipeline::ImportStep(name(".step")).ok);
    EXPECT_TRUE(IoPipeline::ImportIges(name(".igs")).ok);
    EXPECT_TRUE(IoPipeline::ImportStl(name(".stl")).ok);
    EXPECT_TRUE(IoPipeline::Import3mf(name(".3mf")).ok);
}

} // namespace
