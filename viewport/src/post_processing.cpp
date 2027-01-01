#include "spark3d/viewport/post_processing.hpp"

#include "spark3d/viewport/vtk_von_mises_filter.hpp"

#include <vtkCellArray.h>
#include <vtkCellType.h>
#include <vtkCommand.h>
#include <vtkCompositeDataSet.h>
#include <vtkCutter.h>
#include <vtkDataArray.h>
#include <vtkDiscretizableColorTransferFunction.h>
#include <vtkDoubleArray.h>
#include <vtkImplicitPlaneRepresentation.h>
#include <vtkImplicitPlaneWidget2.h>
#include <vtkLineSource.h>
#include <vtkMultiBlockDataSet.h>
#include <vtkNew.h>
#include <vtkOpenFOAMReader.h>
#include <vtkPlane.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkScalarBarActor.h>
#include <vtkScalarBarWidget.h>
#include <vtkStreamTracer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkWarpVector.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace spark3d::viewport {

namespace {

class PlaneSliceCallback : public vtkCommand {
public:
    static PlaneSliceCallback* New() { return new PlaneSliceCallback; }
    vtkPlane* plane = nullptr;

    void Execute(vtkObject* caller, unsigned long, void*) override {
        auto* widget = reinterpret_cast<vtkImplicitPlaneWidget2*>(caller);
        if (!widget || !plane) return;
        auto* rep = reinterpret_cast<vtkImplicitPlaneRepresentation*>(widget->GetRepresentation());
        if (rep) {
            rep->GetPlane(plane);
        }
    }
};

std::vector<double> ParseFrdFloats(const std::string& line, std::size_t startCol) {
    std::vector<double> vals;
    if (startCol >= line.size()) return vals;
    const std::size_t n = line.size();
    std::size_t i = startCol;
    while (i < n) {
        while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= n) break;
        const std::size_t begin = i;
        if (line[i] == '+' || line[i] == '-') ++i;
        while (i < n && ((line[i] >= '0' && line[i] <= '9') || line[i] == '.')) ++i;
        if (i < n && (line[i] == 'E' || line[i] == 'e')) {
            ++i;
            if (i < n && (line[i] == '+' || line[i] == '-')) ++i;
            // Fortran FRD scientific format uses fixed 3-digit exponents (e.g. E+002)
            // with no separator before the next positive number.
            int expDigits = 0;
            while (i < n && (line[i] >= '0' && line[i] <= '9') && expDigits < 3) {
                ++i;
                ++expDigits;
            }
        }
        if (i == begin) {
            ++i;
            continue;
        }
        try {
            vals.push_back(std::stod(line.substr(begin, i - begin)));
        } catch (...) {
        }
    }
    return vals;
}

int ParseFixedInt(const std::string& line, std::size_t pos, std::size_t len) {
    if (pos >= line.size()) return 0;
    const std::string s = line.substr(pos, len);
    try {
        return std::stoi(s);
    } catch (...) {
        return 0;
    }
}

} // namespace

namespace {

/// Reads a result file of CalculiX
class ResultReading {
public:
    ResultReading(const std::filesystem::path& frdPath, std::string* errorOut) : frdPath_(frdPath), errorOut_(errorOut) {}

    vtkSmartPointer<vtkUnstructuredGrid> Run();

private:
    enum class Section { None,
                         Nodes,
                         Elements,
                         Disp,
                         Stress };

    void ReadLine();

    const std::filesystem::path& frdPath_;
    std::string* errorOut_;
    vtkSmartPointer<vtkUnstructuredGrid> grid_;
    vtkNew<vtkPoints> points_;
    std::unordered_map<int, vtkIdType> nodeIdToIdx_;
    vtkNew<vtkDoubleArray> disp_;
    vtkNew<vtkDoubleArray> stress_;
    Section section_{};
    std::string line_;
    int pendingElemType_ = 0;
};

vtkSmartPointer<vtkUnstructuredGrid> ResultReading::Run() {
    std::ifstream ifs(frdPath_);
    if (!ifs) {
        if (errorOut_) *errorOut_ = "LoadCalculixFrd: unable to open file " + frdPath_.string();
        return nullptr;
    }

    grid_ = vtkSmartPointer<vtkUnstructuredGrid>::New();

    disp_->SetName("Displacement");
    disp_->SetNumberOfComponents(3);

    stress_->SetName("Stress");
    stress_->SetNumberOfComponents(6);

    section_ = Section::None;

    while (std::getline(ifs, line_)) {
        if (line_.size() < 3) continue;

        if (line_.rfind("    2C", 0) == 0) {
            section_ = Section::Nodes;
            continue;
        }
        if (line_.rfind("    3C", 0) == 0) {
            section_ = Section::Elements;
            continue;
        }
        if (line_.rfind(" -4  DISP", 0) == 0) {
            section_ = Section::Disp;
            disp_->SetNumberOfTuples(points_->GetNumberOfPoints());
            disp_->Fill(0.0);
            continue;
        }
        if (line_.rfind(" -4  STRESS", 0) == 0) {
            section_ = Section::Stress;
            stress_->SetNumberOfTuples(points_->GetNumberOfPoints());
            stress_->Fill(0.0);
            continue;
        }
        if (line_.rfind(" -4", 0) == 0) {
            section_ = Section::None;
            continue;
        }
        if (line_.rfind(" -3", 0) == 0) {
            section_ = Section::None;
            continue;
        }

        ReadLine();
    }

    if (points_->GetNumberOfPoints() == 0) {
        if (errorOut_) *errorOut_ = "LoadCalculixFrd: no nodes parsed from " + frdPath_.string();
        return nullptr;
    }

    grid_->SetPoints(points_);
    if (disp_->GetNumberOfTuples() == points_->GetNumberOfPoints()) {
        grid_->GetPointData()->AddArray(disp_);
        grid_->GetPointData()->SetActiveVectors("Displacement");
    }
    if (stress_->GetNumberOfTuples() == points_->GetNumberOfPoints()) {
        grid_->GetPointData()->AddArray(stress_);
    }
    return grid_;
}

void ResultReading::ReadLine() {
    if (section_ == Section::Nodes && line_.rfind(" -1", 0) == 0) {
        const int nid = ParseFixedInt(line_, 3, 10);
        const auto coords = ParseFrdFloats(line_, 13);
        if (coords.size() >= 3) {
            const vtkIdType idx = points_->InsertNextPoint(coords[0], coords[1], coords[2]);
            nodeIdToIdx_[nid] = idx;
        }
    } else if (section_ == Section::Elements) {
        if (line_.rfind(" -1", 0) == 0) {
            pendingElemType_ = ParseFixedInt(line_, 13, 5);
        } else if (line_.rfind(" -2", 0) == 0) {
            std::istringstream iss(line_.substr(3));
            std::vector<vtkIdType> conn;
            int nid = 0;
            while (iss >> nid) {
                const auto it = nodeIdToIdx_.find(nid);
                if (it != nodeIdToIdx_.end()) {
                    conn.push_back(it->second);
                }
            }
            if (pendingElemType_ == 1 && conn.size() >= 8) {
                grid_->InsertNextCell(VTK_HEXAHEDRON, 8, conn.data());
            } else if (pendingElemType_ == 3 && conn.size() >= 4) {
                grid_->InsertNextCell(VTK_TETRA, 4, conn.data());
            } else if (pendingElemType_ == 6 && conn.size() >= 10) {
                grid_->InsertNextCell(VTK_QUADRATIC_TETRA, 10, conn.data());
            }
        }
    } else if (section_ == Section::Disp && line_.rfind(" -1", 0) == 0) {
        const int nid = ParseFixedInt(line_, 3, 10);
        const auto it = nodeIdToIdx_.find(nid);
        if (it != nodeIdToIdx_.end()) {
            const auto v = ParseFrdFloats(line_, 13);
            if (v.size() >= 3) {
                disp_->SetTuple3(it->second, v[0], v[1], v[2]);
            }
        }
    } else if (section_ == Section::Stress && line_.rfind(" -1", 0) == 0) {
        const int nid = ParseFixedInt(line_, 3, 10);
        const auto it = nodeIdToIdx_.find(nid);
        if (it != nodeIdToIdx_.end()) {
            const auto v = ParseFrdFloats(line_, 13);
            if (v.size() >= 6) {
                double s[6]{v[0], v[1], v[2], v[3], v[4], v[5]};
                stress_->SetTuple(it->second, s);
            }
        }
    }
}

} // namespace

vtkSmartPointer<vtkUnstructuredGrid> PostProcessing::LoadCalculixFrd(
    const std::filesystem::path& frdPath,
    std::string* errorOut) {
    return ResultReading(frdPath, errorOut).Run();
}

vtkSmartPointer<vtkUnstructuredGrid> PostProcessing::LoadVtu(
    const std::filesystem::path& vtuPath,
    std::string* errorOut) {
    if (!std::filesystem::exists(vtuPath)) {
        if (errorOut) *errorOut = "LoadVtu: file not found: " + vtuPath.string();
        return nullptr;
    }
    vtkNew<vtkXMLUnstructuredGridReader> reader;
    reader->SetFileName(vtuPath.string().c_str());
    reader->Update();
    auto out = vtkSmartPointer<vtkUnstructuredGrid>::New();
    out->DeepCopy(reader->GetOutput());
    return out;
}

vtkSmartPointer<vtkUnstructuredGrid> PostProcessing::LoadOpenFoamCase(
    const std::filesystem::path& foamPath,
    std::string* errorOut) {
    if (!std::filesystem::exists(foamPath)) {
        if (errorOut) *errorOut = "LoadOpenFoamCase: path not found: " + foamPath.string();
        return nullptr;
    }
    vtkNew<vtkOpenFOAMReader> reader;
    reader->SetFileName(foamPath.string().c_str());
    reader->Update();

    vtkMultiBlockDataSet* mb = reader->GetOutput();
    if (!mb || mb->GetNumberOfBlocks() == 0) {
        if (errorOut) *errorOut = "LoadOpenFoamCase: empty OpenFOAM dataset";
        return nullptr;
    }
    auto* ugrid = vtkUnstructuredGrid::SafeDownCast(mb->GetBlock(0));
    if (!ugrid) {
        if (errorOut) *errorOut = "LoadOpenFoamCase: internal mesh block is not unstructured grid";
        return nullptr;
    }
    auto out = vtkSmartPointer<vtkUnstructuredGrid>::New();
    out->DeepCopy(ugrid);
    return out;
}

PostProcessSummary PostProcessing::ComputeVonMisesSummary(
    vtkUnstructuredGrid* grid,
    vtkSmartPointer<vtkUnstructuredGrid>* outWithVm) {
    PostProcessSummary summary;
    if (!grid || grid->GetNumberOfPoints() == 0) {
        summary.error = "ComputeVonMisesSummary: null or empty grid";
        return summary;
    }

    vtkNew<vtkVonMisesStressFilter> filter;
    filter->SetInputData(grid);
    filter->Update();

    auto* result = vtkUnstructuredGrid::SafeDownCast(filter->GetOutput());
    if (!result) {
        summary.error = "ComputeVonMisesSummary: filter produced no output grid";
        return summary;
    }

    summary.ok = true;
    summary.nodeCount = static_cast<std::size_t>(result->GetNumberOfPoints());
    summary.cellCount = static_cast<std::size_t>(result->GetNumberOfCells());

    if (vtkDataArray* vm = result->GetPointData()->GetArray("VonMisesStress")) {
        double range[2]{};
        vm->GetRange(range);
        summary.minVonMises = range[0];
        summary.maxVonMises = range[1];
    }

    if (vtkDataArray* disp = result->GetPointData()->GetArray("Displacement")) {
        double maxMag = 0.0;
        for (vtkIdType i = 0; i < disp->GetNumberOfTuples(); ++i) {
            double v[3]{};
            disp->GetTuple(i, v);
            const double mag = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (mag > maxMag) maxMag = mag;
        }
        summary.maxDisplacement = maxMag;
    }

    if (outWithVm) {
        auto copy = vtkSmartPointer<vtkUnstructuredGrid>::New();
        copy->DeepCopy(result);
        *outWithVm = copy;
    }
    return summary;
}

vtkSmartPointer<vtkDiscretizableColorTransferFunction> PostProcessing::BuildColorTransferFunction(
    ColorMapPreset preset,
    double minVal,
    double maxVal) {
    auto lut = vtkSmartPointer<vtkDiscretizableColorTransferFunction>::New();
    const double hi = (maxVal > minVal) ? maxVal : (minVal + 1.0);
    const double mid = 0.5 * (minVal + hi);

    if (preset == ColorMapPreset::CoolToWarm) {
        lut->AddRGBPoint(minVal, 0.230, 0.299, 0.754);
        lut->AddRGBPoint(mid, 0.865, 0.865, 0.865);
        lut->AddRGBPoint(hi, 0.706, 0.016, 0.150);
    } else {
        // Viridis perceptual colormap control points
        lut->AddRGBPoint(minVal, 0.267, 0.005, 0.329);
        lut->AddRGBPoint(minVal + 0.25 * (hi - minVal), 0.229, 0.322, 0.545);
        lut->AddRGBPoint(mid, 0.128, 0.567, 0.551);
        lut->AddRGBPoint(minVal + 0.75 * (hi - minVal), 0.369, 0.789, 0.383);
        lut->AddRGBPoint(hi, 0.993, 0.906, 0.144);
    }
    lut->DiscretizeOff();
    lut->Build();
    return lut;
}

vtkSmartPointer<vtkScalarBarWidget> PostProcessing::CreateScalarBarWidget(
    vtkRenderWindowInteractor* interactor,
    vtkDiscretizableColorTransferFunction* lut,
    const std::string& title) {
    auto widget = vtkSmartPointer<vtkScalarBarWidget>::New();
    widget->SetInteractor(interactor);
    widget->GetScalarBarActor()->SetLookupTable(lut);
    widget->GetScalarBarActor()->SetTitle(title.c_str());
    widget->GetScalarBarActor()->SetNumberOfLabels(5);
    widget->RepositionableOn();
    widget->ResizableOn();
    widget->EnabledOn();
    return widget;
}

vtkSmartPointer<vtkWarpVector> PostProcessing::BuildWarpFilter(
    vtkUnstructuredGrid* grid,
    double scaleFactor) {
    auto warp = vtkSmartPointer<vtkWarpVector>::New();
    warp->SetInputData(grid);
    warp->SetScaleFactor(scaleFactor);
    warp->Update();
    return warp;
}

vtkSmartPointer<vtkCutter> PostProcessing::BuildSliceCutter(
    vtkUnstructuredGrid* grid,
    vtkRenderWindowInteractor* interactor,
    vtkSmartPointer<vtkImplicitPlaneWidget2>* outWidget) {
    double bounds[6]{};
    grid->GetBounds(bounds);

    auto plane = vtkSmartPointer<vtkPlane>::New();
    plane->SetOrigin(
        0.5 * (bounds[0] + bounds[1]),
        0.5 * (bounds[2] + bounds[3]),
        0.5 * (bounds[4] + bounds[5]));
    plane->SetNormal(0.0, 1.0, 0.0);

    auto cutter = vtkSmartPointer<vtkCutter>::New();
    cutter->SetInputData(grid);
    cutter->SetCutFunction(plane);
    cutter->Update();

    if (outWidget && interactor) {
        auto rep = vtkSmartPointer<vtkImplicitPlaneRepresentation>::New();
        rep->SetPlaceFactor(1.25);
        rep->PlaceWidget(bounds);
        rep->SetOrigin(plane->GetOrigin());
        rep->SetNormal(plane->GetNormal());

        auto widget = vtkSmartPointer<vtkImplicitPlaneWidget2>::New();
        widget->SetInteractor(interactor);
        widget->SetRepresentation(rep);

        vtkNew<PlaneSliceCallback> cb;
        cb->plane = plane;
        widget->AddObserver(vtkCommand::InteractionEvent, cb);
        widget->On();
        *outWidget = widget;
    }
    return cutter;
}

vtkSmartPointer<vtkStreamTracer> PostProcessing::BuildStreamlines(
    vtkUnstructuredGrid* grid,
    const std::string& velocityArrayName,
    double maxPropagation) {
    double bounds[6]{};
    grid->GetBounds(bounds);

    vtkNew<vtkLineSource> seed;
    seed->SetPoint1(bounds[0], bounds[2], bounds[4]);
    seed->SetPoint2(bounds[0], bounds[3], bounds[5]);
    seed->SetResolution(16);

    auto tracer = vtkSmartPointer<vtkStreamTracer>::New();
    tracer->SetInputData(grid);
    tracer->SetSourceConnection(seed->GetOutputPort());
    tracer->SetInputArrayToProcess(
        0, 0, 0, vtkDataObject::FIELD_ASSOCIATION_POINTS, velocityArrayName.c_str());
    tracer->SetMaximumPropagation(maxPropagation);
    tracer->SetIntegrationDirectionToForward();
    return tracer;
}

} // namespace spark3d::viewport
