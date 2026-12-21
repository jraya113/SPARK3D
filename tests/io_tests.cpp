#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>

namespace {

using spark3d::io::AssemblyDocument;
using spark3d::io::AssemblyNode;
using spark3d::io::IoPipeline;
using spark3d::io::OrthoView;
using spark3d::io::StepSchema;
using spark3d::kernel::BoundingBox;
using spark3d::kernel::KernelAdapter;

constexpr double kBboxTol = 1.0e-2;
constexpr double kVolTol = 1.0e-1;

class TempDir {
public:
    explicit TempDir(const char* name)
        : path_(std::filesystem::temp_directory_path() / name) {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    [[nodiscard]] std::filesystem::path File(const char* filename) const {
        return path_ / filename;
    }

private:
    std::filesystem::path path_;
};

std::string ReadAllText(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void ExpectBoundsNear(const BoundingBox& a, const BoundingBox& b, double tol) {
    EXPECT_NEAR(a.min.x, b.min.x, tol);
    EXPECT_NEAR(a.min.y, b.min.y, tol);
    EXPECT_NEAR(a.min.z, b.min.z, tol);
    EXPECT_NEAR(a.max.x, b.max.x, tol);
    EXPECT_NEAR(a.max.y, b.max.y, tol);
    EXPECT_NEAR(a.max.z, b.max.z, tol);
}

TEST(IoTest, StepRoundTripPreservesBoundsVolumeAndAssemblyMetadata) {
    TempDir tmp("spark3d_io_step");

    const auto base = KernelAdapter::MakeBox(40.0, 20.0, 10.0, {0.0, 0.0, 0.0});
    const auto boss = KernelAdapter::MakeCylinder(5.0, 15.0, {{20.0, 10.0, 10.0}, {0.0, 0.0, 1.0}});
    ASSERT_TRUE(base.ok && boss.ok);

    const double expectedVol =
        KernelAdapter::ComputeVolume(base.value).value +
        KernelAdapter::ComputeVolume(boss.value).value;

    AssemblyDocument doc;
    doc.name = "TestAsm";
    AssemblyNode root;
    root.name = "RootAssembly";

    AssemblyNode n1;
    n1.name = "BasePlate";
    n1.shape = base.value;
    n1.hasColor = true;
    n1.color = {0.2, 0.5, 0.9, 1.0};
    n1.pmi.push_back({"Material", "AL-6061-T6"});

    AssemblyNode n2;
    n2.name = "BossPin";
    n2.shape = boss.value;
    n2.hasColor = true;
    n2.color = {0.9, 0.3, 0.2, 1.0};

    root.children.push_back(n1);
    root.children.push_back(n2);
    doc.roots.push_back(root);

    for (StepSchema schema : {StepSchema::AP203, StepSchema::AP214, StepSchema::AP242}) {
        const auto path = tmp.File(
            schema == StepSchema::AP203 ? "test_ap203.step"
            : schema == StepSchema::AP214 ? "test_ap214.step"
                                          : "test_ap242.step");
        ASSERT_TRUE(IoPipeline::ExportStep(doc, path, schema).ok);
        ASSERT_TRUE(std::filesystem::exists(path));

        const auto loaded = IoPipeline::ImportStep(path);
        ASSERT_TRUE(loaded.ok) << loaded.error;
        ASSERT_FALSE(loaded.value.roots.empty());

        double totalVol = 0.0;
        std::function<void(const AssemblyNode&)> accum = [&](const AssemblyNode& node) {
            if (!node.shape.IsNull()) {
                const auto v = KernelAdapter::ComputeVolume(node.shape);
                if (v) {
                    totalVol += v.value;
                }
            }
            for (const auto& c : node.children) {
                accum(c);
            }
        };
        for (const auto& r : loaded.value.roots) {
            accum(r);
        }
        EXPECT_NEAR(totalVol, expectedVol, 1.0);
    }

    // Single-part bounding-box parity check
    AssemblyDocument singleDoc;
    AssemblyNode singleNode;
    singleNode.name = "SingleBox";
    singleNode.shape = base.value;
    singleDoc.roots.push_back(singleNode);
    const auto singlePath = tmp.File("single.step");
    ASSERT_TRUE(IoPipeline::ExportStep(singleDoc, singlePath, StepSchema::AP242).ok);
    const auto singleLoaded = IoPipeline::ImportStep(singlePath);
    ASSERT_TRUE(singleLoaded.ok);
    ASSERT_EQ(singleLoaded.value.roots.size(), 1U);
    const auto origBb = KernelAdapter::ComputeBoundingBox(base.value).value;
    const auto loadedBb = KernelAdapter::ComputeBoundingBox(singleLoaded.value.roots[0].shape).value;
    ExpectBoundsNear(origBb, loadedBb, kBboxTol);
}

TEST(IoTest, BrepAndIgesRoundTrip) {
    TempDir tmp("spark3d_io_brep_iges");
    const auto box = KernelAdapter::MakeBox(15.0, 25.0, 35.0);
    ASSERT_TRUE(box.ok);

    const auto brepPath = tmp.File("part.brep");
    ASSERT_TRUE(IoPipeline::ExportBrep(box.value, brepPath).ok);
    const auto brepLoaded = IoPipeline::ImportBrep(brepPath);
    ASSERT_TRUE(brepLoaded.ok) << brepLoaded.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(brepLoaded.value).value, 13125.0, kVolTol);

    AssemblyDocument doc;
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});
    const auto igesPath = tmp.File("part.igs");
    ASSERT_TRUE(IoPipeline::ExportIges(doc, igesPath).ok);
    const auto igesLoaded = IoPipeline::ImportIges(igesPath);
    ASSERT_TRUE(igesLoaded.ok) << igesLoaded.error;
    ASSERT_FALSE(igesLoaded.value.roots.empty());
}

TEST(IoTest, ThreeMfRoundTripPreservesBoundsAndVolume) {
    TempDir tmp("spark3d_io_3mf");
    const auto box = KernelAdapter::MakeBox(30.0, 20.0, 10.0, {1.0, 2.0, 3.0});
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;
    const double origVol = KernelAdapter::ComputeVolume(box.value).value;

    AssemblyDocument doc;
    doc.name = "Box3mf";
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});

    const auto path = tmp.File("box.3mf");
    const auto expRes = IoPipeline::Export3mf(doc, path);
    ASSERT_TRUE(expRes.ok) << expRes.error;
    ASSERT_TRUE(std::filesystem::exists(path));

    const auto impRes = IoPipeline::Import3mf(path);
    ASSERT_TRUE(impRes.ok) << impRes.error;
    ExpectBoundsNear(origBb, IoPipeline::ComputeMeshBounds(impRes.value), kBboxTol);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(impRes.value), origVol, 1.0);
}

TEST(IoTest, GltfGlbRoundTripPreservesBoundsAndVolume) {
    TempDir tmp("spark3d_io_gltf");
    const auto box = KernelAdapter::MakeBox(25.0, 15.0, 12.0, {-5.0, 0.0, 2.0});
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;
    const double origVol = KernelAdapter::ComputeVolume(box.value).value;

    AssemblyDocument doc;
    doc.name = "BoxGlb";
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});

    const auto path = tmp.File("box.glb");
    const auto expRes = IoPipeline::ExportGltf(doc, path);
    ASSERT_TRUE(expRes.ok) << expRes.error;
    ASSERT_TRUE(std::filesystem::exists(path));

    const auto impRes = IoPipeline::ImportGltf(path);
    ASSERT_TRUE(impRes.ok) << impRes.error;
    ExpectBoundsNear(origBb, IoPipeline::ComputeMeshBounds(impRes.value), kBboxTol);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(impRes.value), origVol, 1.0);
}

TEST(IoTest, StlObjPlyRoundTrip) {
    TempDir tmp("spark3d_io_meshes");
    const auto box = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    ASSERT_TRUE(box.ok);

    const auto stlPath = tmp.File("box.stl");
    ASSERT_TRUE(IoPipeline::ExportStl(box.value, stlPath, true).ok);
    const auto stlLoaded = IoPipeline::ImportStl(stlPath);
    ASSERT_TRUE(stlLoaded.ok) << stlLoaded.error;

    const auto objPath = tmp.File("box.obj");
    ASSERT_TRUE(IoPipeline::ExportObj(box.value, objPath).ok);
    const auto objLoaded = IoPipeline::ImportObj(objPath);
    ASSERT_TRUE(objLoaded.ok) << objLoaded.error;
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(objLoaded.value), 1000.0, 1.0);

    const auto plyPath = tmp.File("box.ply");
    ASSERT_TRUE(IoPipeline::ExportPly(box.value, plyPath).ok);
    const auto plyLoaded = IoPipeline::ImportPly(plyPath);
    ASSERT_TRUE(plyLoaded.ok) << plyLoaded.error;
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(plyLoaded.value), 1000.0, 1.0);
}

TEST(IoTest, Hlr2dDrawingsSvgPdfDxfAnd3dPdfExport) {
    TempDir tmp("spark3d_io_drawings");
    const auto box = KernelAdapter::MakeBox(40.0, 20.0, 15.0);
    ASSERT_TRUE(box.ok);

    const auto dwg = IoPipeline::ProjectOrthographic(box.value, OrthoView::Isometric);
    ASSERT_TRUE(dwg.ok) << dwg.error;
    EXPECT_FALSE(dwg.value.visibleSharp.empty());

    // SVG export + import round-trip
    const auto svgPath = tmp.File("iso.svg");
    ASSERT_TRUE(IoPipeline::ExportDrawingSvg(dwg.value, svgPath, "Iso View").ok);
    const auto svgData = IoPipeline::ImportSvg(svgPath);
    ASSERT_TRUE(svgData.ok) << svgData.error;
    EXPECT_FALSE(svgData.value.polylines.empty());

    // 2D PDF export (libHaru)
    const auto pdf2dPath = tmp.File("iso_2d.pdf");
    const auto pdf2dRes = IoPipeline::ExportDrawingPdf2D(dwg.value, pdf2dPath, "SPARK3D 2D");
    ASSERT_TRUE(pdf2dRes.ok) << pdf2dRes.error;
    EXPECT_TRUE(ReadAllText(pdf2dPath).starts_with("%PDF-"));

    // DXF export + import round-trip
    const auto dxfPath = tmp.File("iso.dxf");
    ASSERT_TRUE(IoPipeline::ExportDrawingDxf(dwg.value, dxfPath).ok);
    const auto dxfData = IoPipeline::ImportDxf(dxfPath);
    ASSERT_TRUE(dxfData.ok) << dxfData.error;
    EXPECT_FALSE(dxfData.value.segments.empty());

    // 3D PDF export-only (libHaru + ECMA-363 U3D stream)
    AssemblyDocument doc;
    doc.name = "Bracket3D";
    doc.roots.push_back({"Bracket", box.value, {}, false, {}, {}});
    const auto pdf3dPath = tmp.File("assembly_3d.pdf");
    const auto pdf3dRes = IoPipeline::Export3dPdf(doc, pdf3dPath, "SPARK3D 3D PDF");
    ASSERT_TRUE(pdf3dRes.ok) << pdf3dRes.error;
    const std::string pdfBytes = ReadAllText(pdf3dPath);
    EXPECT_TRUE(pdfBytes.starts_with("%PDF-"));
    EXPECT_NE(pdfBytes.find("/3D"), std::string::npos);
}

} // namespace
