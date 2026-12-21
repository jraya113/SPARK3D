#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/solvers/solver_runner.hpp"
#include "spark3d/viewport/post_processing.hpp"

#include <gtest/gtest.h>

#include <vtkActor.h>
#include <vtkCutter.h>
#include <vtkDataSetMapper.h>
#include <vtkDiscretizableColorTransferFunction.h>
#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkWarpVector.h>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

using spark3d::kernel::KernelAdapter;
using spark3d::meshing::GmshMesher;
using spark3d::meshing::MeshExportFormat;
using spark3d::meshing::MeshOptions;
using spark3d::solvers::CalculixJob;
using spark3d::solvers::SolverRunner;
using spark3d::viewport::ColorMapPreset;
using spark3d::viewport::PostProcessing;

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
    [[nodiscard]] std::filesystem::path Path() const { return path_; }
    [[nodiscard]] std::filesystem::path File(const char* f) const { return path_ / f; }

private:
    std::filesystem::path path_;
};

TEST(CaeTest, CantileverBeamCalculixSmokeTestAndVonMisesPostProcessing) {
    TempDir tmp("spark3d_cantilever");

    // 1. Build structured cantilever beam mesh: L=100 mm, W=10 mm, H=10 mm
    const auto meshPath = tmp.File("mesh.inp");
    const auto meshRes = GmshMesher::WriteStructuredHexMeshInp(100.0, 10.0, 10.0, 20, 4, 4, meshPath);
    ASSERT_TRUE(meshRes.ok) << meshRes.error;
    EXPECT_EQ(meshRes.value.elementCount, 320U);

    // 2. Write full CalculiX input deck (Steel E=210 GPa, nu=0.3, tip load -1000 N in Z)
    const auto deckPath = tmp.File("cantilever.inp");
    ASSERT_TRUE(SolverRunner::WriteCantileverDeck(meshPath, deckPath, 210000.0, 0.3, -1000.0));

    // 3. Locate stock CalculiX (ccx.exe) installed via tools-manifest.json
    const auto ccxExe = SolverRunner::FindExecutable("ccx.exe", "C:/SPARK3D/toolchains/calculix");
    if (ccxExe.empty()) {
        GTEST_SKIP() << "CalculiX ccx.exe not installed (run scripts/setup_tools.ps1 -Tools calculix)";
    }

    // 4. Execute ccx out-of-process with live log streaming
    int logLines = 0;
    CalculixJob job;
    job.jobName = "cantilever";
    job.workDir = tmp.Path();
    job.ccxExecutable = ccxExe;
    job.onLogLine = [&](const std::string&) { ++logLines; };

    const auto runRes = SolverRunner::RunCalculix(job);
    ASSERT_TRUE(runRes.ok) << runRes.error << "\n" << runRes.logText;
    EXPECT_GT(logLines, 0);
    ASSERT_FALSE(runRes.outputPath.empty());
    ASSERT_TRUE(std::filesystem::exists(runRes.outputPath));

    // 5. Parse real .frd file into vtkUnstructuredGrid and compute von Mises stress
    std::string loadErr;
    const auto grid = PostProcessing::LoadCalculixFrd(runRes.outputPath, &loadErr);
    ASSERT_NE(grid, nullptr) << loadErr;
    EXPECT_GT(grid->GetNumberOfPoints(), 0);
    EXPECT_GT(grid->GetNumberOfCells(), 0);

    vtkSmartPointer<vtkUnstructuredGrid> vmGrid;
    const auto summary = PostProcessing::ComputeVonMisesSummary(grid, &vmGrid);
    ASSERT_TRUE(summary.ok) << summary.error;
    ASSERT_NE(vmGrid, nullptr);

    // Compare against Euler-Bernoulli cantilever theory:
    //   I = b*h^3/12 = 833.33 mm^4
    //   Tip deflection ~ P*L^3/(3*E*I) = 1.905 mm
    //   Max bending stress ~ M*c/I = 600 MPa (coarse C3D8 ~300-650 MPa)
    std::cout << "[CANTILEVER FEA] nodes=" << summary.nodeCount
              << " cells=" << summary.cellCount
              << " maxDisp=" << summary.maxDisplacement << " mm"
              << " vonMises=[" << summary.minVonMises << ", " << summary.maxVonMises << "] MPa"
              << std::endl;
    EXPECT_GT(summary.maxDisplacement, 1.0);
    EXPECT_LT(summary.maxDisplacement, 3.0);
    EXPECT_GT(summary.maxVonMises, 200.0);
    EXPECT_LT(summary.maxVonMises, 800.0);
    EXPECT_TRUE(std::isfinite(summary.maxVonMises));

    // 6. Verify ParaView-style filters & colormaps + offscreen VTK render
    const auto coolWarm = PostProcessing::BuildColorTransferFunction(
        ColorMapPreset::CoolToWarm, summary.minVonMises, summary.maxVonMises);
    const auto viridis = PostProcessing::BuildColorTransferFunction(
        ColorMapPreset::Viridis, summary.minVonMises, summary.maxVonMises);
    ASSERT_NE(coolWarm, nullptr);
    ASSERT_NE(viridis, nullptr);

    const auto warp = PostProcessing::BuildWarpFilter(vmGrid, 5.0);
    ASSERT_NE(warp, nullptr);
    EXPECT_GT(warp->GetOutput()->GetNumberOfPoints(), 0);

    const auto cutter = PostProcessing::BuildSliceCutter(vmGrid, nullptr, nullptr);
    ASSERT_NE(cutter, nullptr);
    EXPECT_GT(cutter->GetOutput()->GetNumberOfPoints(), 0);

    // Render von Mises field in a VTK renderer (offscreen)
    vtkNew<vtkDataSetMapper> mapper;
    mapper->SetInputData(vmGrid);
    mapper->SetLookupTable(coolWarm);
    mapper->SetScalarRange(summary.minVonMises, summary.maxVonMises);
    mapper->ScalarVisibilityOn();

    vtkNew<vtkActor> actor;
    actor->SetMapper(mapper);

    vtkNew<vtkRenderer> renderer;
    renderer->AddActor(actor);
    renderer->ResetCamera();

    vtkNew<vtkRenderWindow> rw;
    rw->OffScreenRenderingOn();
    rw->SetSize(320, 240);
    rw->AddRenderer(renderer);
    rw->Render();
    EXPECT_EQ(rw->GetSize()[0], 320);
}

TEST(CaeTest, GmshLinearMsh22AndCalculixInpApiCheck) {
    TempDir tmp("spark3d_gmsh_occ");
    const auto box = KernelAdapter::MakeBox(20.0, 10.0, 10.0);
    ASSERT_TRUE(box.ok);

    MeshOptions foamOpts;
    foamOpts.minSize = 3.0;
    foamOpts.maxSize = 5.0;
    foamOpts.format = MeshExportFormat::OpenFoamMsh22;
    foamOpts.faceGroups.push_back({"inlet", {0}});

    const auto mshPath = tmp.File("box_foam.msh");
    const auto mshRes = GmshMesher::MeshShapeToFile(box.value, mshPath, foamOpts);
    if (!mshRes.ok && mshRes.error.find("OpenCASCADE") != std::string::npos) {
        // vcpkg's default gmsh build may omit the `occ` feature.
        GTEST_SKIP() << mshRes.error;
    }
    EXPECT_TRUE(mshRes.ok) << mshRes.error;
    if (mshRes.ok) {
        EXPECT_GT(mshRes.value.nodeCount, 0U);
        EXPECT_GT(mshRes.value.elementCount, 0U);
        EXPECT_TRUE(std::filesystem::exists(mshPath));
    }
}

} // namespace
