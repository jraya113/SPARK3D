#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepPrimAPI_MakeBox.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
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

/// Writes an assembly whose only part is in a file of its own, and returns the name of that file.
std::string WriteStepWithExternalPart(const std::string& file) {
    const auto application = XCAFApp_Application::GetApplication();
    opencascade::handle<TDocStd_Document> document;
    application->NewDocument("BinXCAF", document);
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto assembly = shapes->NewShape();
    shapes->AddComponent(assembly, shapes->AddShape(BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape(), false), TopLoc_Location());
    shapes->UpdateAssemblies();
    STEPCAFControl_Writer writer;
    EXPECT_TRUE(writer.Transfer(document, STEPControl_AsIs, "part_"));
    EXPECT_EQ(writer.Write(file.c_str()), IFSelect_RetDone);
    application->Close(document);
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::current_path())) {
        if (const auto name = entry.path().filename().string(); name.starts_with("part_")) {
            return name;
        }
    }
    return {};
}

void ReplaceIn(const std::string& file, const std::string& from, const std::string& to) {
    std::ifstream in(file, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    in.close();
    ASSERT_NE(text.find(from), std::string::npos);
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) {
        text.replace(at, from.size(), to);
    }
    std::ofstream(file, std::ios::binary) << text;
}

TEST(XcafTest, APartKeepsItsColorAndMaterial) {
    const WorkingFolder folder;
    auto doc = BoxDocument();
    auto& box = doc.roots.front();
    box.hasColor = true;
    box.color = {0.2, 0.5, 0.9, 1.0};
    box.material = "Aluminum 6061-T6";
    box.density = 2700.0;
    for (const auto schema : {spark3d::io::StepSchema::AP214, spark3d::io::StepSchema::AP242}) {
        ASSERT_TRUE(IoPipeline::ExportStep(doc, "looks.step", schema));
        const auto read = IoPipeline::ImportStep("looks.step");
        ASSERT_TRUE(read) << read.error;
        ASSERT_EQ(read.value.roots.size(), 1u);
        const auto& back = read.value.roots.front();
        ASSERT_TRUE(back.hasColor);
        EXPECT_NEAR(back.color.r, 0.2, 0.002);
        EXPECT_NEAR(back.color.g, 0.5, 0.002);
        EXPECT_NEAR(back.color.b, 0.9, 0.002);
        EXPECT_EQ(back.material, "Aluminum 6061-T6");
        EXPECT_NEAR(back.density, 2700.0, 0.01);
    }
    // The file has the color as a screen shows it, as other programs write it.
    std::ifstream in("looks.step", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    const auto at = text.find("COLOUR_RGB('',");
    ASSERT_NE(at, std::string::npos);
    EXPECT_NEAR(std::stod(text.substr(at + 14)), 0.2, 0.002);
}

TEST(XcafTest, DensitiesFollowTheUnitOfTheFile) {
    const WorkingFolder folder;
    auto doc = BoxDocument();
    doc.roots.front().material = "Steel";
    doc.roots.front().density = 7850.0;
    ASSERT_TRUE(IoPipeline::ExportStep(doc, "density.step"));
    const auto read = []() {
        const auto file = IoPipeline::ImportStep("density.step");
        EXPECT_TRUE(file) << file.error;
        return file.value.roots.front().density;
    };
    EXPECT_NEAR(read(), 7850.0, 0.01);
    // Grams per cubic centimeter, and what other programs write
    ReplaceIn("density.step", "SI_UNIT($,.GRAM.)", "SI_UNIT(.KILO.,.GRAM.)");
    ReplaceIn("density.step", "SI_UNIT(.CENTI.,.METRE.)", "SI_UNIT($,.METRE.)");
    ReplaceIn("density.step", "MEASURE(7.85)", "MEASURE(7850.)");
    EXPECT_NEAR(read(), 7850.0, 0.01);
    ReplaceIn("density.step", "SI_UNIT($,.METRE.)", "SI_UNIT(.MILLI.,.METRE.)");
    ReplaceIn("density.step", "MEASURE(7850.)", "MEASURE(7.85E-06)");
    EXPECT_NEAR(read(), 7850.0, 0.01);
}

TEST(XcafTest, APartWithoutLooksHasNone) {
    const WorkingFolder folder;
    ASSERT_TRUE(IoPipeline::ExportStep(BoxDocument(), "plain.step"));
    const auto read = IoPipeline::ImportStep("plain.step");
    ASSERT_TRUE(read) << read.error;
    EXPECT_FALSE(read.value.roots.front().hasColor);
    EXPECT_TRUE(read.value.roots.front().material.empty());
    EXPECT_EQ(read.value.roots.front().density, 0.0);
}

/// A box of 10 x 20 x 30 whose two smallest faces are red. The others are blue.
TEST(XcafTest, APartHasTheColorOfMostOfItsFaces) {
    const WorkingFolder folder;
    const auto application = XCAFApp_Application::GetApplication();
    opencascade::handle<TDocStd_Document> document;
    application->NewDocument("BinXCAF", document);
    const auto shape = BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape();
    const auto label = XCAFDoc_DocumentTool::ShapeTool(document->Main())->AddShape(shape, false);
    const auto colors = XCAFDoc_DocumentTool::ColorTool(document->Main());
    int face = 0;
    for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next(), ++face) {
        const bool isSmall = face >= 4; // The last two are 10 x 20.
        const auto piece = XCAFDoc_DocumentTool::ShapeTool(document->Main())->AddSubShape(label, faces.Current());
        colors->SetColor(piece, Quantity_Color(isSmall ? 1.0 : 0.0, 0.0, isSmall ? 0.0 : 1.0, Quantity_TOC_sRGB), XCAFDoc_ColorSurf);
    }
    STEPCAFControl_Writer writer;
    ASSERT_TRUE(writer.Transfer(document));
    ASSERT_EQ(writer.Write("faces.step"), IFSelect_RetDone);
    application->Close(document);

    const auto read = IoPipeline::ImportStep("faces.step");
    ASSERT_TRUE(read) << read.error;
    const auto& part = read.value.roots.front();
    ASSERT_TRUE(part.hasColor);
    EXPECT_NEAR(part.color.r, 0.0, 0.002);
    EXPECT_NEAR(part.color.b, 1.0, 0.002);
}

TEST(XcafTest, StepPartsInOtherFilesAreReadFromThisComputerOnly) {
    const WorkingFolder folder;
    const auto part = WriteStepWithExternalPart("assembly.stp");
    ASSERT_FALSE(part.empty());
    const auto beside = IoPipeline::ImportStep("assembly.stp");
    ASSERT_TRUE(beside.ok) << beside.error;
    EXPECT_FALSE(beside.value.roots.empty());

    // The file names another computer by itself, or through the file of its part.
    std::filesystem::copy_file("assembly.stp", "far.stp");
    ReplaceIn("far.stp", part, "//server/parts/" + part);
    const auto far = IoPipeline::ImportStep("far.stp");
    EXPECT_FALSE(far.ok);
    EXPECT_NE(far.error.find("another computer (server)"), std::string::npos) << far.error;
    std::filesystem::remove(part);
    std::filesystem::rename("far.stp", part);
    const auto through = IoPipeline::ImportStep("assembly.stp");
    EXPECT_FALSE(through.ok);
    EXPECT_NE(through.error.find("another computer (server)"), std::string::npos) << through.error;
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

    EXPECT_TRUE(IoPipeline::ExportStep(doc, "a.step").ok);
    EXPECT_TRUE(IoPipeline::ExportIges(doc, "a.igs").ok);
    EXPECT_TRUE(IoPipeline::ExportBrep(box, "a.brep").ok);
    EXPECT_TRUE(IoPipeline::ExportStl(box, "a.stl").ok);
    EXPECT_TRUE(IoPipeline::ExportObj(doc, "a.obj").ok);
    EXPECT_TRUE(IoPipeline::ExportPly(doc, "a.ply").ok);
    EXPECT_TRUE(IoPipeline::ExportGltf(doc, "a.glb").ok);
    EXPECT_TRUE(IoPipeline::Export3mf(doc, "a.3mf").ok);
    EXPECT_TRUE(IoPipeline::Export3dPdf(doc, "a3d.pdf").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingSvg(view.value, "a.svg").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingPdf2D(view.value, "a.pdf").ok);
    EXPECT_TRUE(IoPipeline::ExportDrawingDxf(view.value, "a.dxf").ok);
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
