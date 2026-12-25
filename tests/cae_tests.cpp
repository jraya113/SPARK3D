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

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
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

    // 3. Locate stock CalculiX (ccx / ccx.exe) dynamically from toolchains/ or PATH
#ifdef _WIN32
    auto ccxExe = SolverRunner::FindExecutable("ccx.exe");
    if (ccxExe.empty()) ccxExe = SolverRunner::FindExecutable("ccx_static.exe");
#else
    auto ccxExe = SolverRunner::FindExecutable("ccx");
#endif
    ASSERT_FALSE(ccxExe.empty())
        << "CalculiX executable not found in toolchains/ or PATH (run scripts/setup_tools)";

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

    // Compare against Euler-Bernoulli cantilever theory & verified 20x4x4 C3D8 reference:
    //   I = b*h^3/12 = 833.33 mm^4
    //   Euler-Bernoulli tip deflection = P*L^3/(3*E*I) = 1.905 mm (C3D8 shear-locking ~1.717 mm)
    //   Euler-Bernoulli root bending stress = M*c/I = 600 MPa (C3D8 nodal extrapolation ~498.8 MPa)
    std::cout << "[CANTILEVER FEA] nodes=" << summary.nodeCount
              << " cells=" << summary.cellCount
              << " maxDisp=" << summary.maxDisplacement << " mm"
              << " vonMises=[" << summary.minVonMises << ", " << summary.maxVonMises << "] MPa"
              << std::endl;
    EXPECT_GT(summary.maxDisplacement, 1.55);
    EXPECT_LT(summary.maxDisplacement, 2.05);
    EXPECT_GE(summary.minVonMises, 0.0);
    EXPECT_GT(summary.maxVonMises, 440.0);
    EXPECT_LT(summary.maxVonMises, 580.0);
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

#ifndef _WIN32
// Solved on several cores, about one run in a hundred of CalculiX 2.21 gave a wrong result without an error.
TEST(CaeTest, CalculixSolvesTheEquationsOnOneCore) {
    TempDir tmp("spark3d_ccx_cores");
    const auto program = tmp.File("ccx");
    std::ofstream(program) << "#!/bin/sh\necho \"all=$OMP_NUM_THREADS equations=$CCX_NPROC_EQUATION_SOLVER\"\n";
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);

    CalculixJob job;
    job.workDir = tmp.Path();
    job.ccxExecutable = program;
    job.threads = 4;
    const auto run = SolverRunner::RunCalculix(job);
    ASSERT_TRUE(run.ok) << run.error;
    EXPECT_NE(run.logText.find("all=4 equations=1"), std::string::npos) << run.logText;
}

TEST(CaeTest, CancelEndsASolverThatDoesNotListen) {
    TempDir tmp("spark3d_ccx_cancel");
    const auto program = tmp.File("ccx");
    std::ofstream(program) << "#!/bin/sh\ntrap '' TERM\nsleep 60 &\necho $!\nwhile true; do sleep 1; done\n";
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);

    std::atomic<bool> cancel = false;
    std::string child;
    CalculixJob job;
    job.workDir = tmp.Path();
    job.ccxExecutable = program;
    job.cancelToken = &cancel;
    job.onLogLine = [&](const std::string& line) {
        child = line;
        cancel = true;
    };
    const auto start = std::chrono::steady_clock::now();
    const auto run = SolverRunner::RunCalculix(job);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(20));
    EXPECT_TRUE(run.cancelled);
    EXPECT_FALSE(run.ok);
    // What it started has ended too. It can still be in the list of processes, as a zombie.
    std::string state;
    for (int i = 0; i < 50; ++i) {
        std::ifstream file("/proc/" + child + "/stat");
        // The process can end between opening and reading. std::getline then reads nothing, but an iterator throws.
        state.clear();
        std::getline(file, state);
        if (state.empty() || state.find(") Z") != std::string::npos) {
            state.clear();
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    EXPECT_TRUE(state.empty()) << state;
}
#endif

TEST(CaeTest, SolverLookupIgnoresTheCurrentFolder) {
    TempDir tmp("spark3d_solver_lookup_test");
    const std::string name = "spark3d_planted_solver";
    const auto planted = tmp.Path() / "toolchains" / name;
    std::filesystem::create_directories(planted.parent_path());
    std::ofstream(planted) << "x";

    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(tmp.Path());
    const auto found = SolverRunner::FindExecutable(name);
    spark3d::solvers::OpenFoamJob job;
    job.caseDir = tmp.Path();
    job.solverName = name;
    const auto run = SolverRunner::RunOpenFoam(job);
    std::filesystem::current_path(previous);

    EXPECT_TRUE(found.empty()) << found;
    EXPECT_FALSE(run.ok);
    EXPECT_NE(run.error.find("not found"), std::string::npos) << run.error;
    // An explicit folder is still searched.
    EXPECT_EQ(SolverRunner::FindExecutable(name, tmp.Path()), planted);
}

TEST(CaeTest, GmshLinearMsh22AndCalculixInpApiCheck) {
    TempDir tmp("spark3d_gmsh_occ");
    const auto box = KernelAdapter::MakeBox(20.0, 10.0, 10.0);
    ASSERT_TRUE(box.ok);

    // 1. OpenFOAM linear MSH 2.2 ASCII export via real in-memory OCCT -> Gmsh bridge
    MeshOptions foamOpts;
    foamOpts.minSize = 3.0;
    foamOpts.maxSize = 5.0;
    foamOpts.format = MeshExportFormat::OpenFoamMsh22;
    foamOpts.faceGroups.push_back({"inlet", {0}});

    const auto mshPath = tmp.File("box_foam.msh");
    const auto mshRes = GmshMesher::MeshShapeToFile(box.value, mshPath, foamOpts);
    ASSERT_TRUE(mshRes.ok) << mshRes.error;
    EXPECT_GT(mshRes.value.nodeCount, 0U);
    EXPECT_GT(mshRes.value.elementCount, 0U);
    EXPECT_EQ(mshRes.value.elementOrder, 1);
    EXPECT_TRUE(std::filesystem::exists(mshPath));

    // 2. CalculiX quadratic .inp export via real in-memory OCCT -> Gmsh bridge
    MeshOptions inpOpts;
    inpOpts.minSize = 4.0;
    inpOpts.maxSize = 6.0;
    inpOpts.elementOrder = 2;
    inpOpts.format = MeshExportFormat::CalculixInp;
    inpOpts.faceGroups.push_back({"FIXED", {0}});

    const auto inpPath = tmp.File("box_ccx.inp");
    const auto inpRes = GmshMesher::MeshShapeToFile(box.value, inpPath, inpOpts);
    ASSERT_TRUE(inpRes.ok) << inpRes.error;
    EXPECT_GT(inpRes.value.nodeCount, 0U);
    EXPECT_GT(inpRes.value.elementCount, 0U);
    EXPECT_EQ(inpRes.value.elementOrder, 2);
    EXPECT_TRUE(std::filesystem::exists(inpPath));
}

} // namespace
