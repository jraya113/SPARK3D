#pragma once

#include <vtkSmartPointer.h>

#include <filesystem>
#include <string>

class vtkActor;
class vtkCutter;
class vtkDiscretizableColorTransferFunction;
class vtkImplicitPlaneWidget2;
class vtkRenderer;
class vtkRenderWindowInteractor;
class vtkScalarBarWidget;
class vtkStreamTracer;
class vtkUnstructuredGrid;
class vtkWarpVector;

namespace spark3d::viewport {

enum class ColorMapPreset {
    CoolToWarm,
    Viridis,
};

struct PostProcessSummary {
    bool ok = false;
    std::size_t nodeCount = 0;
    std::size_t cellCount = 0;
    double minVonMises = 0.0;
    double maxVonMises = 0.0;
    double maxDisplacement = 0.0;
    std::string error;
};

/// ParaView-style VTK post-processing pipeline helpers:
/// - CalculiX .frd ASCII parser + .vtu reader (vtkXMLUnstructuredGridReader)
/// - Native OpenFOAM reader (vtkOpenFOAMReader)
/// - Multi-threaded vtkVonMisesStressFilter
/// - Cool-to-Warm & Viridis vtkDiscretizableColorTransferFunction
/// - Interactive vtkWarpVector, vtkImplicitPlaneWidget2 + vtkCutter,
///   vtkStreamTracer, and draggable vtkScalarBarWidget
class PostProcessing {
public:
    /// Parses a CalculiX ASCII .frd result file (nodes, C3D8/C3D4/C3D10 elements,
    /// DISP vectors, and STRESS 6-component tensors) into a vtkUnstructuredGrid.
    [[nodiscard]] static vtkSmartPointer<vtkUnstructuredGrid> LoadCalculixFrd(
        const std::filesystem::path& frdPath,
        std::string* errorOut = nullptr);

    /// Loads a VTK XML UnstructuredGrid (.vtu) result file.
    [[nodiscard]] static vtkSmartPointer<vtkUnstructuredGrid> LoadVtu(
        const std::filesystem::path& vtuPath,
        std::string* errorOut = nullptr);

    /// Loads a native OpenFOAM case directory (.foam file) via vtkOpenFOAMReader.
    [[nodiscard]] static vtkSmartPointer<vtkUnstructuredGrid> LoadOpenFoamCase(
        const std::filesystem::path& foamPath,
        std::string* errorOut = nullptr);

    /// Runs vtkVonMisesStressFilter and summarizes min/max von Mises & displacement.
    [[nodiscard]] static PostProcessSummary ComputeVonMisesSummary(
        vtkUnstructuredGrid* grid,
        vtkSmartPointer<vtkUnstructuredGrid>* outWithVm = nullptr);

    /// Builds a Cool-to-Warm or Viridis vtkDiscretizableColorTransferFunction.
    [[nodiscard]] static vtkSmartPointer<vtkDiscretizableColorTransferFunction>
    BuildColorTransferFunction(ColorMapPreset preset, double minVal, double maxVal);

    /// Configures a draggable vtkScalarBarWidget bound to an interactor.
    [[nodiscard]] static vtkSmartPointer<vtkScalarBarWidget> CreateScalarBarWidget(
        vtkRenderWindowInteractor* interactor,
        vtkDiscretizableColorTransferFunction* lut,
        const std::string& title = "von Mises (MPa)");

    /// Builds an interactive vtkWarpVector deformation filter.
    [[nodiscard]] static vtkSmartPointer<vtkWarpVector> BuildWarpFilter(
        vtkUnstructuredGrid* grid,
        double scaleFactor = 1.0);

    /// Builds a vtkCutter slice filter backed by an interactive vtkImplicitPlaneWidget2.
    [[nodiscard]] static vtkSmartPointer<vtkCutter> BuildSliceCutter(
        vtkUnstructuredGrid* grid,
        vtkRenderWindowInteractor* interactor,
        vtkSmartPointer<vtkImplicitPlaneWidget2>* outWidget = nullptr);

    /// Builds a vtkStreamTracer CFD streamline filter over a velocity vector field.
    [[nodiscard]] static vtkSmartPointer<vtkStreamTracer> BuildStreamlines(
        vtkUnstructuredGrid* grid,
        const std::string& velocityArrayName = "U",
        double maxPropagation = 100.0);
};

} // namespace spark3d::viewport
