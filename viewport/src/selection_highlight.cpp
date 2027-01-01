#include "selection_highlight.hpp"

#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_DisplayModeFilter.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IVtk_Types.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <vtkActor.h>
#include <vtkAppendPolyData.h>
#include <vtkCellArray.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <algorithm>

namespace spark3d::viewport {

SelectionHighlight::SelectionHighlight(const SceneState& scene) : scene_(scene) {
    Build(selected_);
    Build(hover_);
}

void SelectionHighlight::SetCut(const Cut& cut) const {
    CutActor(selected_.actor, cut);
    CutActor(hover_.actor, cut);
}

void SelectionHighlight::Build(Picture& to) const {
    to.mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    to.mapper->SetResolveCoincidentTopologyToPolygonOffset();
    // Together with the global values this leaves out the slope, or a face that is seen from its
    // edge would show through the ones in front of it.
    to.mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.0, -4.0);
    to.mapper->SetRelativeCoincidentTopologyLineOffsetParameters(-3.0, -3.0);
    to.mapper->SetRelativeCoincidentTopologyPointOffsetParameter(-3.0);
    to.mapper->ScalarVisibilityOff();

    to.actor = vtkSmartPointer<vtkActor>::New();
    to.actor->SetMapper(to.mapper);
    to.actor->PickableOff();
    to.actor->VisibilityOff();
    to.actor->GetProperty()->SetLighting(false);
    scene_.renderer->AddActor(to.actor);
}

void SelectionHighlight::Show(const Picture& on, const std::vector<SelectionInfo>& shownItems, double strength) const {
    vtkNew<vtkAppendPolyData> all;
    bool any = false;
    for (const auto& item : shownItems) {
        if (item.kind == SelectionKind::Vertex || item.kind == SelectionKind::Sketch) {
            if (const auto own = OwnPicture(item)) {
                all->AddInputData(own);
                any = true;
            }
            continue;
        }
        const TopoDS_Shape shape = scene_.ShapeOf(item);
        if (shape.IsNull() || scene_.IsHidden(item.bodyId)) {
            continue;
        }
        const auto moved = scene_.shifted.find(item.bodyId);
        IVtkOCC_Shape::Handle ivtkSub =
            new IVtkOCC_Shape(moved == scene_.shifted.end() ? shape : shape.Moved(TopLoc_Location(moved->second)));
        vtkNew<IVtkTools_ShapeDataSource> source;
        source->SetShape(ivtkSub);
        source->Update();
        // Face and outline, without the helper lines that OCCT draws across faces
        vtkNew<IVtkTools_DisplayModeFilter> shown;
        shown->SetInputConnection(source->GetOutputPort());
        shown->SetDisplayMode(DM_Wireframe);
        auto types = shown->MeshTypesForMode(DM_Wireframe);
        types.Remove(MT_IsoLine);
        // A scene_.preview stands on the chosen areas, so their outline is enough then.
        if (item.kind == SelectionKind::Face || (item.kind == SelectionKind::Area && scene_.preview.empty())) {
            types.Add(MT_ShadedFace);
        }
        shown->SetMeshTypesForMode(DM_Wireframe, types);
        shown->Update();
        all->AddInputData(shown->GetOutput());
        any = true;
    }
    if (!any) {
        on.actor->VisibilityOff();
        return;
    }
    all->Update();
    on.mapper->SetInputData(all->GetOutput());
    vtkProperty* look = on.actor->GetProperty();
    look->SetColor(0.0, 0.47, 0.84);
    const auto has = [&shownItems](SelectionKind kind) {
        return std::any_of(shownItems.begin(), shownItems.end(), [kind](const auto& item) { return item.kind == kind; });
    };
    look->SetLineWidth(has(SelectionKind::Edge) || has(SelectionKind::Sketch) ? 5.0F : 2.5F);
    look->SetPointSize(static_cast<float>(std::min(4.5 * scene_.pickRadius, 18.0))); // A corner is a square of this many pixels.
    if (has(SelectionKind::Face) || has(SelectionKind::Area)) {
        look->SetRepresentationToSurface();
        look->SetOpacity(0.55 * strength);
    } else {
        look->SetRepresentationToWireframe();
        look->SetOpacity(strength);
    }
    on.actor->VisibilityOn();
}

vtkSmartPointer<vtkPolyData> SelectionHighlight::OwnPicture(const SelectionInfo& item) const {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    auto data = vtkSmartPointer<vtkPolyData>::New();
    data->SetPoints(points);
    if (item.kind == SelectionKind::Vertex) {
        const auto at = scene_.CornerPoint(item);
        if (!at || scene_.IsHidden(item.bodyId)) {
            return nullptr;
        }
        cells->InsertNextCell(1);
        cells->InsertCellPoint(points->InsertNextPoint(at->data()));
        data->SetVerts(cells);
        return data;
    }
    const SketchGeometry* sketch = scene_.DrawnSketch(item.bodyId);
    if (!sketch) {
        return nullptr;
    }
    for (const auto& line : sketch->lines) {
        cells->InsertNextCell(static_cast<int>(line.size()));
        for (const auto& p : line) {
            cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
        }
    }
    data->SetLines(cells);
    return data;
}

} // namespace spark3d::viewport
