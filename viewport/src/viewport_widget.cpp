#include "spark3d/viewport/viewport_widget.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_DisplayModeFilter.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IVtkTools_ShapeObject.hxx>
#include <IVtkTools_ShapePicker.hxx>
#include <IVtk_Types.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <vtkActor.h>
#include <vtkAxesActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkDataSet.h>
#include <vtkDoubleArray.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkIdTypeArray.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkOrientationMarkerWidget.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkSelectionNode.h>
#include <vtkSmartPointer.h>
#include <vtkThreshold.h>
#include <vtkDataSetMapper.h>

#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPoint>
#include <QShowEvent>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <unordered_map>

namespace spark3d::viewport {

namespace {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

TopoDS_Shape ToOcctShape(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

void ConfigurePolygonOffset() {
    // Prevent Z-fighting globally between shaded B-Rep faces, wireframe edges,
    // pick highlights, and co-located simulation overlays in the same vtkRenderer.
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(-1.5, -1.5);
}

struct BodyRenderEntry {
    std::string bodyId;
    TopoDS_Shape occtShape;
    IVtkOCC_Shape::Handle ivtkShape;
    vtkSmartPointer<IVtkTools_ShapeDataSource> dataSource;
    vtkSmartPointer<vtkPolyDataMapper> shadedMapper;
    vtkSmartPointer<vtkActor> shadedActor;
    vtkSmartPointer<vtkPolyDataMapper> edgeMapper;
    vtkSmartPointer<vtkActor> edgeActor;
    ShapeIndexedMap faceMap;
    ShapeIndexedMap edgeMap;
    std::vector<document::FaceRef> faceRefs;
    std::vector<document::EdgeRef> edgeRefs;
};

} // namespace

struct ViewportWidget::Impl {
    vtkSmartPointer<vtkGenericOpenGLRenderWindow> renderWindow;
    vtkSmartPointer<vtkRenderer> renderer;
    vtkSmartPointer<IVtkTools_ShapePicker> shapePicker;
    vtkSmartPointer<vtkActor> highlightActor;
    vtkSmartPointer<vtkPolyDataMapper> highlightMapper;
    vtkSmartPointer<vtkScalarBarActor> scalarBar;
    vtkSmartPointer<vtkOrientationMarkerWidget> axesWidget;

    std::unordered_map<std::string, BodyRenderEntry> bodies;
    std::unordered_map<vtkActor*, std::string> actorToBodyId;

    SelectionInfo selection{};
    DisplayMode displayMode = DisplayMode::ShadedWithEdges;
    IVtk_IdType nextShapeId = 1;
    QPoint pressPos{};
    bool hasPress = false;
    bool cameraInitialized = false;

    void BuildHighlightActor() {
        highlightMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        highlightMapper->SetResolveCoincidentTopologyToPolygonOffset();
        highlightMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-2.0, -2.0);
        highlightMapper->SetRelativeCoincidentTopologyLineOffsetParameters(-3.0, -3.0);

        highlightActor = vtkSmartPointer<vtkActor>::New();
        highlightActor->SetMapper(highlightMapper);
        highlightActor->PickableOff();
        highlightActor->VisibilityOff();
        highlightActor->GetProperty()->SetColor(1.0, 0.62, 0.08);
        highlightActor->GetProperty()->SetOpacity(0.85);
        highlightActor->GetProperty()->SetLineWidth(4.0);
        highlightActor->GetProperty()->SetLighting(false);
        renderer->AddActor(highlightActor);
    }

    void BuildScalarBar() {
        scalarBar = vtkSmartPointer<vtkScalarBarActor>::New();
        scalarBar->SetTitle("Simulation");
        scalarBar->SetNumberOfLabels(5);
        scalarBar->SetMaximumWidthInPixels(80);
        scalarBar->VisibilityOff();
        renderer->AddViewProp(scalarBar);
    }

    void ClearBodies() {
        for (auto& [id, entry] : bodies) {
            if (entry.shadedActor) {
                shapePicker->RemoveSelectableActor(entry.shadedActor);
                renderer->RemoveActor(entry.shadedActor);
            }
            if (entry.edgeActor) {
                shapePicker->RemoveSelectableActor(entry.edgeActor);
                renderer->RemoveActor(entry.edgeActor);
            }
        }
        bodies.clear();
        actorToBodyId.clear();
        highlightActor->VisibilityOff();
    }

    void ApplyDisplayMode(BodyRenderEntry& entry) {
        switch (displayMode) {
        case DisplayMode::ShadedWithEdges:
            entry.shadedActor->VisibilityOn();
            entry.shadedActor->GetProperty()->SetRepresentationToSurface();
            entry.edgeActor->VisibilityOn();
            break;
        case DisplayMode::Shaded:
            entry.shadedActor->VisibilityOn();
            entry.shadedActor->GetProperty()->SetRepresentationToSurface();
            entry.edgeActor->VisibilityOff();
            break;
        case DisplayMode::Wireframe:
            entry.shadedActor->VisibilityOn();
            entry.shadedActor->GetProperty()->SetRepresentationToWireframe();
            entry.edgeActor->VisibilityOn();
            break;
        }
    }

    void UpdateHighlightForSelection() {
        if (selection.kind == SelectionKind::None || selection.bodyId.empty()) {
            highlightActor->VisibilityOff();
            return;
        }
        const auto it = bodies.find(selection.bodyId);
        if (it == bodies.end()) {
            highlightActor->VisibilityOff();
            return;
        }
        const BodyRenderEntry& entry = it->second;

        TopoDS_Shape subShape;
        if (selection.kind == SelectionKind::Face && selection.occtIndex >= 0 &&
            selection.occtIndex < entry.faceMap.Extent()) {
            subShape = entry.faceMap.FindKey(selection.occtIndex + 1);
            highlightActor->GetProperty()->SetRepresentationToSurface();
            highlightActor->GetProperty()->SetColor(1.0, 0.58, 0.05);
            highlightActor->GetProperty()->SetOpacity(0.55);
        } else if (selection.kind == SelectionKind::Edge && selection.occtIndex >= 0 &&
                   selection.occtIndex < entry.edgeMap.Extent()) {
            subShape = entry.edgeMap.FindKey(selection.occtIndex + 1);
            highlightActor->GetProperty()->SetRepresentationToWireframe();
            highlightActor->GetProperty()->SetColor(0.05, 0.85, 1.0);
            highlightActor->GetProperty()->SetOpacity(1.0);
            highlightActor->GetProperty()->SetLineWidth(5.0);
        } else if (selection.kind == SelectionKind::Body) {
            subShape = entry.occtShape;
            highlightActor->GetProperty()->SetRepresentationToWireframe();
            highlightActor->GetProperty()->SetColor(1.0, 0.72, 0.15);
            highlightActor->GetProperty()->SetOpacity(0.8);
            highlightActor->GetProperty()->SetLineWidth(2.5);
        }

        if (subShape.IsNull()) {
            highlightActor->VisibilityOff();
            return;
        }

        IVtkOCC_Shape::Handle ivtkSub = new IVtkOCC_Shape(subShape);
        vtkNew<IVtkTools_ShapeDataSource> subSource;
        subSource->SetShape(ivtkSub);
        subSource->Update();

        highlightMapper->SetInputData(subSource->GetOutput());
        highlightActor->VisibilityOn();
    }

    int ResolveSubShapeIndex(const BodyRenderEntry& entry, IVtk_IdType subId, bool isFace) const {
        if (!entry.ivtkShape) {
            return -1;
        }
        const TopoDS_Shape picked = entry.ivtkShape->GetSubShape(subId);
        if (picked.IsNull()) {
            return -1;
        }
        const ShapeIndexedMap& map = isFace ? entry.faceMap : entry.edgeMap;
        const int idx = map.FindIndex(picked);
        return idx > 0 ? (idx - 1) : -1;
    }

    std::string FindStableSubId(const BodyRenderEntry& entry, int occtIdx, bool isFace) const {
        if (isFace) {
            for (const auto& f : entry.faceRefs) {
                if (f.currentIndex == occtIdx) {
                    return f.id;
                }
            }
        } else {
            for (const auto& e : entry.edgeRefs) {
                if (e.currentIndex == occtIdx) {
                    return e.id;
                }
            }
        }
        return {};
    }
};

ViewportWidget::ViewportWidget(QWidget* parent)
    : QVTKOpenGLNativeWidget(parent),
      impl_(std::make_unique<Impl>()) {
    ConfigurePolygonOffset();

    impl_->renderWindow = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
    setRenderWindow(impl_->renderWindow);

    impl_->renderer = vtkSmartPointer<vtkRenderer>::New();
    impl_->renderer->GradientBackgroundOn();
    impl_->renderer->SetBackground(0.93, 0.95, 0.98);
    impl_->renderer->SetBackground2(0.68, 0.76, 0.86);
    impl_->renderer->AutomaticLightCreationOn();
    impl_->renderWindow->AddRenderer(impl_->renderer);

    vtkNew<vtkInteractorStyleTrackballCamera> style;
    if (impl_->renderWindow->GetInteractor()) {
        impl_->renderWindow->GetInteractor()->SetInteractorStyle(style);
    }

    impl_->shapePicker = vtkSmartPointer<IVtkTools_ShapePicker>::New();
    impl_->shapePicker->SetRenderer(impl_->renderer);
    impl_->shapePicker->SetPixelTolerance(4);

    impl_->BuildHighlightActor();
    impl_->BuildScalarBar();

    // Bottom-left 3D RGB Coordinate Triad Gizmo matching Autodesk Inventor (Red X, Green Y, Blue Z)
    if (impl_->renderWindow->GetInteractor()) {
        auto axes = vtkSmartPointer<vtkAxesActor>::New();
        axes->SetTotalLength(1.2, 1.2, 1.2);
        axes->AxisLabelsOn();
        impl_->axesWidget = vtkSmartPointer<vtkOrientationMarkerWidget>::New();
        impl_->axesWidget->SetOrientationMarker(axes);
        impl_->axesWidget->SetInteractor(impl_->renderWindow->GetInteractor());
        impl_->axesWidget->SetViewport(0.0, 0.0, 0.16, 0.22);
        impl_->axesWidget->SetEnabled(1);
        impl_->axesWidget->InteractiveOff();
    }

    setMinimumSize(320, 240);
    setFocusPolicy(Qt::StrongFocus);
}

ViewportWidget::~ViewportWidget() = default;

void ViewportWidget::SyncDocument(const document::ICommandSession& session) {
    const CameraState savedCam = CaptureCameraState();
    const bool hadCamera = impl_->cameraInitialized;

    impl_->ClearBodies();

    const auto bodyList = session.ListBodies();
    for (const auto& summary : bodyList) {
        const auto shapeRes = session.GetBodyShape(summary.id);
        if (!shapeRes || shapeRes.value.IsNull()) {
            continue;
        }
        TopoDS_Shape occt = ToOcctShape(shapeRes.value);
        if (occt.IsNull()) {
            continue;
        }

        BodyRenderEntry entry;
        entry.bodyId = summary.id;
        entry.occtShape = occt;
        entry.ivtkShape = new IVtkOCC_Shape(occt);
        entry.ivtkShape->SetId(impl_->nextShapeId++);
        TopExp::MapShapes(occt, TopAbs_FACE, entry.faceMap);
        TopExp::MapShapes(occt, TopAbs_EDGE, entry.edgeMap);
        entry.faceRefs = session.ListFaces(summary.id);
        entry.edgeRefs = session.ListEdges(summary.id);

        entry.dataSource = vtkSmartPointer<IVtkTools_ShapeDataSource>::New();
        entry.dataSource->SetShape(entry.ivtkShape);
        entry.dataSource->Update();

        // Shaded B-Rep face pipeline (polygon offset +1.0 to sit behind edges)
        vtkNew<IVtkTools_DisplayModeFilter> shadedFilter;
        shadedFilter->SetInputConnection(entry.dataSource->GetOutputPort());
        shadedFilter->SetDisplayMode(DM_Shading);
        shadedFilter->SetSmoothShading(true);

        entry.shadedMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        entry.shadedMapper->SetInputConnection(shadedFilter->GetOutputPort());
        entry.shadedMapper->SetResolveCoincidentTopologyToPolygonOffset();
        entry.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);

        entry.shadedActor = vtkSmartPointer<vtkActor>::New();
        entry.shadedActor->SetMapper(entry.shadedMapper);
        entry.shadedActor->GetProperty()->SetColor(0.76, 0.80, 0.85);
        entry.shadedActor->GetProperty()->SetSpecular(0.35);
        entry.shadedActor->GetProperty()->SetSpecularPower(28.0);
        entry.shadedActor->GetProperty()->SetDiffuse(0.78);
        entry.shadedActor->GetProperty()->SetAmbient(0.20);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.shadedActor);

        // Crisp topological edge overlay (negative polygon offset to prevent Z-fighting)
        vtkNew<IVtkTools_DisplayModeFilter> wireFilter;
        wireFilter->SetInputConnection(entry.dataSource->GetOutputPort());
        wireFilter->SetDisplayMode(DM_Wireframe);

        entry.edgeMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        entry.edgeMapper->SetInputConnection(wireFilter->GetOutputPort());
        entry.edgeMapper->SetResolveCoincidentTopologyToPolygonOffset();
        entry.edgeMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.5, -1.5);
        entry.edgeMapper->SetRelativeCoincidentTopologyLineOffsetParameters(-2.0, -2.0);

        entry.edgeActor = vtkSmartPointer<vtkActor>::New();
        entry.edgeActor->SetMapper(entry.edgeMapper);
        entry.edgeActor->GetProperty()->SetColor(0.12, 0.16, 0.22);
        entry.edgeActor->GetProperty()->SetLineWidth(1.25);
        entry.edgeActor->GetProperty()->SetLighting(false);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.edgeActor);

        impl_->ApplyDisplayMode(entry);
        impl_->renderer->AddActor(entry.shadedActor);
        impl_->renderer->AddActor(entry.edgeActor);
        impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, true);
        impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, true);
        impl_->actorToBodyId[entry.shadedActor.Get()] = summary.id;
        impl_->actorToBodyId[entry.edgeActor.Get()] = summary.id;
        impl_->bodies[summary.id] = std::move(entry);
    }

    if (!hadCamera && !impl_->bodies.empty()) {
        SetStandardView(StandardView::Isometric);
        impl_->cameraInitialized = true;
    } else if (hadCamera) {
        RestoreCameraState(savedCam);
    }

    impl_->UpdateHighlightForSelection();
    RefreshView();
}

SelectionInfo ViewportWidget::PickAtPixel(int x, int y) {
    SelectionInfo result;
    if (impl_->bodies.empty() || height() <= 0) {
        return result;
    }

    // VTK uses bottom-left pixel origin in framebuffer pixels (handle HiDPI scaling).
    const double dpr = devicePixelRatioF();
    const int fbW = static_cast<int>(std::lround(width() * dpr));
    const int fbH = static_cast<int>(std::lround(height() * dpr));
    if (impl_->renderWindow && (impl_->renderWindow->GetSize()[0] == 0 ||
                                impl_->renderWindow->GetSize()[1] == 0)) {
        impl_->renderWindow->SetSize(fbW, fbH);
    }
    const double vtkX = static_cast<double>(x) * dpr;
    const double vtkY = static_cast<double>(height() - y - 1) * dpr;

    impl_->shapePicker->SetRenderer(impl_->renderer);

    // Pick edges first when directly over an edge, else pick faces.
    for (const auto& [bodyId, entry] : impl_->bodies) {
        impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, false);
        impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, true);
    }
    impl_->shapePicker->Pick(vtkX, vtkY, 0.0, impl_->renderer);
    NCollection_List<IVtk_IdType> pickedShapes = impl_->shapePicker->GetPickedShapesIds();

    bool pickedEdge = false;
    if (!pickedShapes.IsEmpty()) {
        const IVtk_IdType shapeId = pickedShapes.First();
        const NCollection_List<IVtk_IdType> subIds = impl_->shapePicker->GetPickedSubShapesIds(shapeId);
        if (!subIds.IsEmpty()) {
            for (const auto& [bodyId, entry] : impl_->bodies) {
                if (entry.ivtkShape && entry.ivtkShape->GetId() == shapeId) {
                    const int idx = impl_->ResolveSubShapeIndex(entry, subIds.First(), false);
                    if (idx >= 0) {
                        result.kind = SelectionKind::Edge;
                        result.bodyId = bodyId;
                        result.occtIndex = idx;
                        result.subId = impl_->FindStableSubId(entry, idx, false);
                        result.label = result.subId.empty() ? (bodyId + "/edge/" + std::to_string(idx))
                                                            : result.subId;
                        pickedEdge = true;
                        break;
                    }
                }
            }
        }
    }

    if (!pickedEdge) {
        for (const auto& [bodyId, entry] : impl_->bodies) {
            impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, false);
            impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, true);
        }
        impl_->shapePicker->Pick(vtkX, vtkY, 0.0, impl_->renderer);
        pickedShapes = impl_->shapePicker->GetPickedShapesIds();
        if (!pickedShapes.IsEmpty()) {
            const IVtk_IdType shapeId = pickedShapes.First();
            const NCollection_List<IVtk_IdType> subIds = impl_->shapePicker->GetPickedSubShapesIds(shapeId);
            if (!subIds.IsEmpty()) {
                for (const auto& [bodyId, entry] : impl_->bodies) {
                    if (entry.ivtkShape && entry.ivtkShape->GetId() == shapeId) {
                        const int idx = impl_->ResolveSubShapeIndex(entry, subIds.First(), true);
                        if (idx >= 0) {
                            result.kind = SelectionKind::Face;
                            result.bodyId = bodyId;
                            result.occtIndex = idx;
                            result.subId = impl_->FindStableSubId(entry, idx, true);
                            result.label = result.subId.empty()
                                               ? (bodyId + "/face/" + std::to_string(idx))
                                               : result.subId;
                            break;
                        }
                    }
                }
            }
        }
    }

    SetSelection(result);
    return result;
}

void ViewportWidget::SetSelection(const SelectionInfo& selection) {
    impl_->selection = selection;
    impl_->UpdateHighlightForSelection();
    RefreshView();
    emit SelectionChanged(impl_->selection);
}

void ViewportWidget::ClearSelection() {
    SetSelection(SelectionInfo{});
}

const SelectionInfo& ViewportWidget::CurrentSelection() const noexcept {
    return impl_->selection;
}

CameraState ViewportWidget::CaptureCameraState() const {
    CameraState state;
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return state;
    }
    cam->GetPosition(state.position.data());
    cam->GetFocalPoint(state.focalPoint.data());
    cam->GetViewUp(state.viewUp.data());
    state.parallelScale = cam->GetParallelScale();
    state.viewAngle = cam->GetViewAngle();
    state.parallelProjection = cam->GetParallelProjection() != 0;
    return state;
}

void ViewportWidget::RestoreCameraState(const CameraState& state) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->SetPosition(state.position.data());
    cam->SetFocalPoint(state.focalPoint.data());
    cam->SetViewUp(state.viewUp.data());
    cam->SetParallelScale(state.parallelScale);
    cam->SetViewAngle(state.viewAngle);
    cam->SetParallelProjection(state.parallelProjection ? 1 : 0);
    impl_->renderer->ResetCameraClippingRange();
    RefreshView();
    emit CameraChanged(state);
}

void ViewportWidget::SetStandardView(StandardView view) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    double pos[3] = {1.0, -1.0, 0.8};
    double up[3] = {0.0, 0.0, 1.0};
    switch (view) {
    case StandardView::Front:
        pos[0] = 0.0; pos[1] = -1.0; pos[2] = 0.0;
        break;
    case StandardView::Back:
        pos[0] = 0.0; pos[1] = 1.0; pos[2] = 0.0;
        break;
    case StandardView::Right:
        pos[0] = 1.0; pos[1] = 0.0; pos[2] = 0.0;
        break;
    case StandardView::Left:
        pos[0] = -1.0; pos[1] = 0.0; pos[2] = 0.0;
        break;
    case StandardView::Top:
        pos[0] = 0.0; pos[1] = 0.0; pos[2] = 1.0;
        up[0] = 0.0; up[1] = 1.0; up[2] = 0.0;
        break;
    case StandardView::Bottom:
        pos[0] = 0.0; pos[1] = 0.0; pos[2] = -1.0;
        up[0] = 0.0; up[1] = 1.0; up[2] = 0.0;
        break;
    case StandardView::Isometric:
        pos[0] = 1.0; pos[1] = -1.0; pos[2] = 0.8;
        break;
    }
    cam->SetFocalPoint(0.0, 0.0, 0.0);
    cam->SetPosition(pos);
    cam->SetViewUp(up);
    impl_->renderer->ResetCamera();
    impl_->cameraInitialized = true;
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::FitAll() {
    impl_->renderer->ResetCamera();
    impl_->cameraInitialized = true;
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::OrbitBy(double deltaAzimuthDeg, double deltaElevationDeg) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Azimuth(deltaAzimuthDeg);
    cam->Elevation(deltaElevationDeg);
    cam->OrthogonalizeViewUp();
    impl_->renderer->ResetCameraClippingRange();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::RollBy(double deltaRollDeg) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Roll(deltaRollDeg);
    cam->OrthogonalizeViewUp();
    impl_->renderer->ResetCameraClippingRange();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::PanBy(double deltaX, double deltaY) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    double fp[3]{};
    double pos[3]{};
    double up[3]{};
    cam->GetFocalPoint(fp);
    cam->GetPosition(pos);
    cam->GetViewUp(up);
    double forward[3] = {fp[0] - pos[0], fp[1] - pos[1], fp[2] - pos[2]};
    double right[3] = {
        forward[1] * up[2] - forward[2] * up[1],
        forward[2] * up[0] - forward[0] * up[2],
        forward[0] * up[1] - forward[1] * up[0],
    };
    const double rLen = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (rLen > 1.0e-9) {
        right[0] /= rLen;
        right[1] /= rLen;
        right[2] /= rLen;
    }
    const double scale = cam->GetDistance() * 0.002;
    for (int i = 0; i < 3; ++i) {
        const double d = (-deltaX * right[i] + deltaY * up[i]) * scale;
        fp[i] += d;
        pos[i] += d;
    }
    cam->SetFocalPoint(fp);
    cam->SetPosition(pos);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::ZoomBy(double factor) {
    if (factor <= 0.01) {
        return;
    }
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Dolly(factor);
    impl_->renderer->ResetCameraClippingRange();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::SetDisplayMode(DisplayMode mode) {
    impl_->displayMode = mode;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyDisplayMode(entry);
    }
    RefreshView();
}

DisplayMode ViewportWidget::CurrentDisplayMode() const noexcept {
    return impl_->displayMode;
}

void ViewportWidget::ShowSimulationOverlay(
    const std::string& bodyId,
    const std::vector<double>& pointScalars) {
    const auto it = impl_->bodies.find(bodyId);
    if (it == impl_->bodies.end() || pointScalars.empty()) {
        return;
    }
    BodyRenderEntry& entry = it->second;
    entry.dataSource->Update();
    vtkPolyData* poly = vtkPolyData::SafeDownCast(entry.shadedMapper->GetInput());
    if (!poly) {
        return;
    }
    const vtkIdType numPts = poly->GetNumberOfPoints();
    if (pointScalars.size() != static_cast<std::size_t>(numPts)) {
        return; // Repeating or truncating values would draw a false result.
    }
    vtkNew<vtkDoubleArray> arr;
    arr->SetName("SimScalar");
    arr->SetNumberOfTuples(numPts);
    for (vtkIdType i = 0; i < numPts; ++i) {
        arr->SetValue(i, pointScalars[static_cast<std::size_t>(i)]);
    }
    poly->GetPointData()->SetScalars(arr);

    double range[2]{};
    arr->GetRange(range);
    vtkNew<vtkLookupTable> lut;
    lut->SetHueRange(0.667, 0.0); // Classic FEA blue -> red colormap
    lut->SetRange(range[0], range[1] > range[0] ? range[1] : range[0] + 1.0);
    lut->Build();

    entry.shadedMapper->SetLookupTable(lut);
    entry.shadedMapper->SetScalarRange(range);
    entry.shadedMapper->ScalarVisibilityOn();
    impl_->scalarBar->SetLookupTable(lut);
    impl_->scalarBar->VisibilityOn();
    RefreshView();
}

void ViewportWidget::ClearSimulationOverlay() {
    for (auto& [id, entry] : impl_->bodies) {
        if (entry.shadedMapper) {
            entry.shadedMapper->ScalarVisibilityOff();
        }
    }
    impl_->scalarBar->VisibilityOff();
    RefreshView();
}

void ViewportWidget::ApplyAppearancePreset(const std::string& presetId) {
    if (presetId.empty() || presetId == "default") {
        for (auto& [id, entry] : impl_->bodies) {
            if (entry.shadedActor) {
                auto* prop = entry.shadedActor->GetProperty();
                prop->SetInterpolationToGouraud();
                prop->SetColor(0.76, 0.80, 0.85);
                prop->SetOpacity(1.0);
                prop->SetSpecular(0.35);
                prop->SetSpecularPower(28.0);
                prop->SetDiffuse(0.78);
                prop->SetAmbient(0.20);
            }
        }
        RefreshView();
        return;
    }
    const auto* mat = FindMaterialPreset(presetId);
    if (!mat) {
        return;
    }
    for (auto& [id, entry] : impl_->bodies) {
        if (entry.shadedActor) {
            ApplyPbrMaterial(entry.shadedActor->GetProperty(), *mat);
        }
    }
    RefreshView();
}

void ViewportWidget::RefreshView() {
    if (impl_->renderer) {
        impl_->renderer->ResetCameraClippingRange();
    }
    if (impl_->renderWindow && isVisible() && context() && context()->isValid()) {
        makeCurrent();
        impl_->renderWindow->Render();
    }
    update();
}

void ViewportWidget::SetLighting(LightingPreset preset) {
    ConfigureHdriEnvironment(impl_->renderer, preset);
    RefreshView();
}

void ViewportWidget::showEvent(QShowEvent* event) {
    QVTKOpenGLNativeWidget::showEvent(event);
    // Schedule a repaint after Qt completes native OpenGL context initialization / reparenting.
    QTimer::singleShot(0, this, [this]() {
        if (impl_->renderer) {
            impl_->renderer->ResetCameraClippingRange();
        }
        update();
    });
}

void ViewportWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        impl_->pressPos = event->pos();
        impl_->hasPress = true;
    }
    QVTKOpenGLNativeWidget::mousePressEvent(event);
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && impl_->hasPress) {
        const QPoint delta = event->pos() - impl_->pressPos;
        impl_->hasPress = false;
        // Treat small movement (< 5 px) as a CAD face/edge pick rather than orbit drag.
        if (delta.manhattanLength() < 5) {
            PickAtPixel(event->pos().x(), event->pos().y());
        } else {
            emit CameraChanged(CaptureCameraState());
        }
    }
    QVTKOpenGLNativeWidget::mouseReleaseEvent(event);
}

} // namespace spark3d::viewport
