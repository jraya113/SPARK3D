#include "body_cut.hpp"

#include "view_styles.hpp"

#include <vtkActor.h>
#include <vtkAlgorithm.h>
#include <vtkAppendPolyData.h>
#include <vtkCleanPolyData.h>
#include <vtkClipPolyData.h>
#include <vtkContourTriangulator.h>
#include <vtkCutter.h>
#include <vtkFeatureEdges.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkTriangleFilter.h>

#include <algorithm>
#include <cstddef>

namespace spark3d::viewport {

namespace {

/// The surface where one plane cuts a mesh, as far as the other plane leaves it there.
vtkSmartPointer<vtkPolyData> CutSurface(vtkPolyData* mesh, vtkPlane* plane, vtkPlane* other, bool either) {
    vtkNew<vtkCutter> outline;
    outline->SetInputData(mesh);
    outline->SetCutFunction(plane);
    outline->GenerateCutScalarsOff();
    // Every face has a mesh of its own, so the pieces of the outline have to be joined.
    vtkNew<vtkCleanPolyData> joined;
    joined->SetInputConnection(outline->GetOutputPort());
    joined->ToleranceIsAbsoluteOn();
    joined->SetAbsoluteTolerance(1.0e-6 * std::max(mesh->GetLength(), 1.0));
    vtkNew<vtkContourTriangulator> filled;
    filled->SetInputConnection(joined->GetOutputPort());
    filled->Update();
    if (!other || filled->GetOutput()->GetNumberOfCells() == 0) {
        return filled->GetOutput();
    }
    vtkNew<vtkClipPolyData> clipped;
    clipped->SetInputConnection(filled->GetOutputPort());
    clipped->SetClipFunction(other);
    clipped->SetInsideOut(either ? 1 : 0);
    vtkNew<vtkTriangleFilter> triangles;
    triangles->SetInputConnection(clipped->GetOutputPort());
    triangles->PassLinesOff();
    triangles->PassVertsOff();
    triangles->Update();
    return triangles->GetOutput();
}

} // namespace

void RemoveCut(BodyRenderEntry& entry, vtkRenderer* renderer) {
    if (entry.cutActor) {
        renderer->RemoveActor(entry.cutActor);
        renderer->RemoveActor(entry.cutBorder);
        entry.cutActor = nullptr;
        entry.cutBorder = nullptr;
    }
}

void ShowCut(const BodyRenderEntry& entry, bool on, DisplayMode mode) {
    if (entry.cutActor) {
        const StyleParts parts = PartsOf(mode);
        entry.cutActor->SetVisibility(on ? 1 : 0);
        entry.cutBorder->SetVisibility(on && (parts.edges || parts.outlines) ? 1 : 0);
    }
}

void ColorCut(const BodyRenderEntry& entry, DisplayMode mode) {
    if (entry.cutActor && PartsOf(mode).faces == FaceLook::Gray) {
        entry.cutActor->GetProperty()->SetColor(0.74, 0.74, 0.74);
    } else if (entry.cutActor) {
        entry.cutActor->GetProperty()->SetColor(0.95, 0.70, 0.42);
    }
}

void CutBody(BodyRenderEntry& entry, vtkRenderer* renderer, const Cut& cut, DisplayMode mode) {
    RemoveCut(entry, renderer);
    CutActor(entry.shadedActor, cut);
    CutActor(entry.edgeActor, cut);
    for (const auto& actor : entry.decalActors) {
        CutActor(actor, cut);
    }
    if (cut.planes.empty()) {
        return;
    }
    entry.shadedMapper->GetInputAlgorithm()->Update();
    vtkNew<vtkPolyData> mesh;
    mesh->ShallowCopy(entry.shadedMapper->GetInput());
    if (mesh->GetNumberOfPoints() == 0) {
        return;
    }
    vtkNew<vtkAppendPolyData> filled;
    const bool isPair = cut.planes.size() == 2;
    for (std::size_t i = 0; i < cut.planes.size(); ++i) {
        filled->AddInputData(CutSurface(mesh, cut.planes[i], isPair ? cut.planes[1 - i] : nullptr, cut.either));
    }
    filled->Update();
    if (filled->GetOutput()->GetNumberOfCells() == 0) {
        return;
    }
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(filled->GetOutput());
    mapper->ScalarVisibilityOff();
    entry.cutActor = vtkSmartPointer<vtkActor>::New();
    entry.cutActor->SetMapper(mapper);
    entry.cutActor->PickableOff();
    entry.cutActor->UseBoundsOff();
    ColorCut(entry, mode);
    entry.cutActor->GetProperty()->SetLighting(false);
    entry.cutActor->SetVisibility(entry.shadedActor->GetVisibility());
    renderer->AddActor(entry.cutActor);

    vtkNew<vtkCleanPolyData> whole;
    whole->SetInputData(filled->GetOutput());
    vtkNew<vtkFeatureEdges> border;
    border->SetInputConnection(whole->GetOutputPort());
    border->FeatureEdgesOff();
    border->ManifoldEdgesOff();
    border->NonManifoldEdgesOff();
    border->ColoringOff();
    border->Update();
    vtkNew<vtkPolyDataMapper> lineMapper;
    lineMapper->SetInputData(border->GetOutput());
    lineMapper->ScalarVisibilityOff();
    lineMapper->SetResolveCoincidentTopologyToPolygonOffset();
    lineMapper->SetRelativeCoincidentTopologyLineOffsetParameters(-2.0, -2.0);
    entry.cutBorder = vtkSmartPointer<vtkActor>::New();
    entry.cutBorder->SetMapper(lineMapper);
    entry.cutBorder->PickableOff();
    entry.cutBorder->UseBoundsOff();
    entry.cutBorder->GetProperty()->SetColor(0.12, 0.16, 0.22);
    entry.cutBorder->GetProperty()->SetLineWidth(1.25);
    entry.cutBorder->GetProperty()->SetLighting(false);
    renderer->AddActor(entry.cutBorder);
    ShowCut(entry, entry.cutActor->GetVisibility() != 0, mode);
}

} // namespace spark3d::viewport
