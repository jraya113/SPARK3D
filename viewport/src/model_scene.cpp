#include "spark3d/viewport/model_scene.hpp"

#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_DisplayModeFilter.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IVtkTools_ShapeObject.hxx>
#include <IVtkTools_ShapePicker.hxx>
#include <IVtk_Types.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkMath.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::viewport {

namespace {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

/// Copies the topology but shares the geometry. Drawing a shape stores its triangles on the
/// topology, and the document's own shape must stay free of them: OCCT would otherwise measure
/// bounding boxes and export meshes from the display triangles.
TopoDS_Shape CopyForDisplay(const kernel::Shape& shape) {
    const TopoDS_Shape& source = kernel::OcctShape(shape);
    if (source.IsNull()) {
        return TopoDS_Shape();
    }
    try {
        return BRepBuilderAPI_Copy(source, false, false).Shape();
    } catch (const Standard_Failure&) {
        return TopoDS_Shape();
    }
}

void ConfigurePolygonOffset() {
    // Prevent Z-fighting globally between shaded B-Rep faces, wireframe edges,
    // pick highlights, and co-located simulation overlays in the same vtkRenderer.
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(-1.5, -1.5);
}

struct BodyRenderEntry {
    kernel::Shape source; // Kept alive so a new shape can never reuse its address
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
    bool hasOverlay = false;
};

struct LineActor {
    vtkSmartPointer<vtkPolyDataMapper> mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    vtkSmartPointer<vtkActor> actor = vtkSmartPointer<vtkActor>::New();

    LineActor() {
        actor->SetMapper(mapper);
        actor->PickableOff();
        actor->VisibilityOff();
        actor->GetProperty()->SetLighting(false);
    }

    void SetLines(const std::vector<std::vector<kernel::Vec3>>& lines) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        for (const auto& line : lines) {
            cells->InsertNextCell(static_cast<vtkIdType>(line.size()));
            for (const auto& p : line) {
                cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
            }
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetLines(cells);
        mapper->SetInputData(data);
    }
};

/// The grid spacing for a model of this size: 1, 10, 100 and so on.
double GridStep(double modelSize) {
    return std::pow(10.0, std::floor(std::log10(std::max(modelSize, 1.0) / 2.0)));
}

} // namespace

struct ModelScene::Impl {
    vtkSmartPointer<vtkRenderer> renderer;
    vtkSmartPointer<IVtkTools_ShapePicker> shapePicker;
    vtkSmartPointer<vtkActor> highlightActor;
    vtkSmartPointer<vtkPolyDataMapper> highlightMapper;

    std::unordered_map<std::string, BodyRenderEntry> bodies;
    std::unordered_set<std::string> hidden;

    std::vector<SketchGeometry> sketches;
    LineActor sketchLines;
    LineActor gridLines;
    LineActor gridAxes;
    double gridSize = 0.0;
    SceneStyle style = SceneStyle::Backdrop;
    double backdrop[2][3]{};
    bool backdropGradient = false;

    SelectionInfo selection{};
    DisplayMode displayMode = DisplayMode::ShadedWithEdges;
    const PbrMaterialSpec* appearance = nullptr; // Null for the plain appearance
    IVtk_IdType nextShapeId = 1;
    bool hasCamera = false;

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

    void AddLineActors() {
        gridLines.actor->GetProperty()->SetColor(0.80, 0.82, 0.85);
        gridAxes.actor->GetProperty()->SetColor(0.62, 0.65, 0.70);
        sketchLines.actor->GetProperty()->SetColor(0.15, 0.39, 0.92);
        sketchLines.actor->GetProperty()->SetLineWidth(2.5);
        for (LineActor* line : {&gridLines, &gridAxes, &sketchLines}) {
            renderer->AddActor(line->actor);
        }
        // The grid must neither shrink the model when fitting the view nor hide its base.
        gridLines.actor->UseBoundsOff();
        gridAxes.actor->UseBoundsOff();
    }

    /// Makes the grid reach well beyond the model.
    void UpdateGrid() {
        if (style != SceneStyle::Paper) {
            return;
        }
        double reach = 50.0;
        for (const auto& [id, entry] : bodies) {
            const double* b = entry.shadedActor->GetBounds();
            for (int i = 0; b && i < 4; ++i) {
                reach = std::max(reach, std::abs(b[i]));
            }
        }
        const double step = GridStep(reach);
        const double size = step * std::ceil(3.0 * reach / step);
        if (size == gridSize) {
            return;
        }
        gridSize = size;
        std::vector<std::vector<kernel::Vec3>> lines;
        const int count = static_cast<int>(std::lround(size / step));
        for (int i = -count; i <= count; ++i) {
            if (i != 0) {
                lines.push_back({{i * step, -size, 0.0}, {i * step, size, 0.0}});
                lines.push_back({{-size, i * step, 0.0}, {size, i * step, 0.0}});
            }
        }
        gridLines.SetLines(lines);
        gridAxes.SetLines({{{0.0, -size, 0.0}, {0.0, size, 0.0}}, {{-size, 0.0, 0.0}, {size, 0.0, 0.0}}});
    }

    void RemoveActors(BodyRenderEntry& entry) {
        shapePicker->RemoveSelectableActor(entry.shadedActor);
        renderer->RemoveActor(entry.shadedActor);
        renderer->RemoveActor(entry.edgeActor);
    }

    void ApplyCurrentAppearance(BodyRenderEntry& entry) {
        vtkProperty* prop = entry.shadedActor->GetProperty();
        if (appearance) {
            ApplyPbrMaterial(prop, *appearance);
            return;
        }
        prop->SetInterpolationToGouraud();
        prop->SetColor(0.76, 0.80, 0.85);
        prop->SetOpacity(1.0);
        prop->SetSpecular(0.35);
        prop->SetSpecularPower(28.0);
        prop->SetDiffuse(0.78);
        prop->SetAmbient(0.20);
        if (style == SceneStyle::Paper) {
            // Light bodies on the light background
            prop->SetColor(0.90, 0.92, 0.95);
            prop->SetAmbient(0.62);
            prop->SetDiffuse(0.42);
            prop->SetSpecular(0.05);
        }
    }

    BodyRenderEntry BuildEntry(const BodyGeometry& body, const TopoDS_Shape& occt) {
        BodyRenderEntry entry;
        entry.source = body.shape;
        entry.occtShape = occt;
        entry.ivtkShape = new IVtkOCC_Shape(occt);
        entry.ivtkShape->SetId(nextShapeId++);
        TopExp::MapShapes(occt, TopAbs_FACE, entry.faceMap);
        TopExp::MapShapes(occt, TopAbs_EDGE, entry.edgeMap);
        entry.faceRefs = body.faces;
        entry.edgeRefs = body.edges;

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
        ApplyCurrentAppearance(entry);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.shadedActor);

        // Crisp topological edge overlay (negative polygon offset to prevent Z-fighting)
        vtkNew<IVtkTools_DisplayModeFilter> wireFilter;
        wireFilter->SetInputConnection(entry.dataSource->GetOutputPort());
        wireFilter->SetDisplayMode(DM_Wireframe);
        // Only real edges: no helper lines across faces and no seams around cylinders.
        auto edgeTypes = wireFilter->MeshTypesForMode(DM_Wireframe);
        edgeTypes.Remove(MT_IsoLine);
        edgeTypes.Remove(MT_SeamEdge);
        wireFilter->SetMeshTypesForMode(DM_Wireframe, edgeTypes);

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

        ApplyDisplayMode(body.id, entry);
        renderer->AddActor(entry.shadedActor);
        renderer->AddActor(entry.edgeActor);
        shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, true);
        shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, true);
        return entry;
    }

    /// Follows the selected face or edge to its new index, or drops it when it is gone.
    void RevalidateSelection(bool bodyRebuilt) {
        if (selection.kind == SelectionKind::None) {
            return;
        }
        const auto it = bodies.find(selection.bodyId);
        if (it == bodies.end()) {
            selection = SelectionInfo{};
            return;
        }
        if (selection.kind == SelectionKind::Body) {
            return;
        }
        if (selection.subId.empty()) {
            if (bodyRebuilt) {
                selection = SelectionInfo{};
            }
            return;
        }
        const auto follow = [this](const auto& refs) {
            const auto ref = std::find_if(refs.begin(), refs.end(), [this](const auto& r) {
                return r.id == selection.subId && r.currentIndex >= 0;
            });
            if (ref == refs.end()) {
                selection = SelectionInfo{};
            } else {
                selection.occtIndex = ref->currentIndex;
            }
        };
        if (selection.kind == SelectionKind::Face) {
            follow(it->second.faceRefs);
        } else {
            follow(it->second.edgeRefs);
        }
    }

    void ApplyDisplayMode(const std::string& bodyId, BodyRenderEntry& entry) {
        if (hidden.contains(bodyId)) {
            entry.shadedActor->VisibilityOff();
            entry.edgeActor->VisibilityOff();
            return;
        }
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
        if (selection.kind == SelectionKind::None || selection.bodyId.empty() || hidden.contains(selection.bodyId)) {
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
            highlightActor->GetProperty()->SetLineWidth(4.0);
            if (style == SceneStyle::Paper) {
                highlightActor->GetProperty()->SetColor(0.12, 0.44, 0.90);
                highlightActor->GetProperty()->SetOpacity(0.45);
            }
        } else if (selection.kind == SelectionKind::Edge && selection.occtIndex >= 0 &&
                   selection.occtIndex < entry.edgeMap.Extent()) {
            subShape = entry.edgeMap.FindKey(selection.occtIndex + 1);
            highlightActor->GetProperty()->SetRepresentationToWireframe();
            if (style == SceneStyle::Paper) {
                highlightActor->GetProperty()->SetColor(0.12, 0.44, 0.90);
            } else {
                highlightActor->GetProperty()->SetColor(0.05, 0.85, 1.0);
            }
            highlightActor->GetProperty()->SetOpacity(1.0);
            highlightActor->GetProperty()->SetLineWidth(5.0);
        } else if (selection.kind == SelectionKind::Body) {
            subShape = entry.occtShape;
            highlightActor->GetProperty()->SetRepresentationToWireframe();
            if (style == SceneStyle::Paper) {
                highlightActor->GetProperty()->SetColor(0.12, 0.44, 0.90);
            } else {
                highlightActor->GetProperty()->SetColor(1.0, 0.72, 0.15);
            }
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

        // Face and outline, without the helper lines that OCCT draws across faces
        vtkNew<IVtkTools_DisplayModeFilter> shown;
        shown->SetInputConnection(subSource->GetOutputPort());
        shown->SetDisplayMode(DM_Wireframe);
        auto types = shown->MeshTypesForMode(DM_Wireframe);
        types.Remove(MT_IsoLine);
        if (selection.kind == SelectionKind::Face) {
            types.Add(MT_ShadedFace);
        }
        shown->SetMeshTypesForMode(DM_Wireframe, types);
        shown->Update();

        highlightMapper->SetInputData(shown->GetOutput());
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

std::vector<BodyGeometry> CaptureBodies(const document::ICommandSession& session) {
    std::vector<BodyGeometry> out;
    for (const auto& summary : session.ListBodies()) {
        const auto shape = session.GetBodyShape(summary.id);
        if (!shape || shape.value.IsNull()) {
            continue;
        }
        out.push_back({summary.id, shape.value, session.ListFaces(summary.id), session.ListEdges(summary.id)});
    }
    return out;
}

bool operator==(const SketchGeometry& a, const SketchGeometry& b) {
    const auto samePoint = [](const kernel::Vec3& p, const kernel::Vec3& q) {
        return p.x == q.x && p.y == q.y && p.z == q.z;
    };
    return a.id == b.id && std::equal(a.lines.begin(), a.lines.end(), b.lines.begin(), b.lines.end(),
                                      [&](const auto& s, const auto& t) {
                                          return std::equal(s.begin(), s.end(), t.begin(), t.end(), samePoint);
                                      });
}

std::vector<SketchGeometry> CaptureSketches(const document::ICommandSession& session) {
    const auto features = session.ListFeatures();
    std::vector<SketchGeometry> out;
    for (const auto& feature : features) {
        const bool isUsed = std::any_of(features.begin(), features.end(), [&](const auto& other) {
            return other.referenceFeatureId == feature.id && !other.suppressed;
        });
        if (feature.type != document::FeatureType::Sketch || !feature.sketch || feature.suppressed || isUsed) {
            continue;
        }
        const kernel::Vec3& o = feature.plane.origin;
        const kernel::Vec3& n = feature.plane.normal;
        const kernel::Vec3& x = feature.plane.xDir;
        const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        SketchGeometry sketch{feature.id, {}};
        for (const auto& curve : document::ProfileOf(*feature.sketch)) {
            std::vector<kernel::Vec3> line;
            for (const auto& p : kernel::SampleCurve(curve)) {
                line.push_back({o.x + p.u * x.x + p.v * y.x, o.y + p.u * x.y + p.v * y.y,
                                o.z + p.u * x.z + p.v * y.z});
            }
            sketch.lines.push_back(std::move(line));
        }
        out.push_back(std::move(sketch));
    }
    return out;
}

ModelScene::ModelScene(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    ConfigurePolygonOffset();
    impl_->renderer = renderer;
    impl_->shapePicker = vtkSmartPointer<IVtkTools_ShapePicker>::New();
    impl_->shapePicker->SetRenderer(renderer);
    impl_->shapePicker->SetPixelTolerance(4);
    impl_->BuildHighlightActor();
    impl_->AddLineActors();
}

ModelScene::~ModelScene() = default;

SceneSyncResult ModelScene::Sync(const std::vector<BodyGeometry>& bodies) {
    SceneSyncResult result;
    const SelectionInfo selectionBefore = impl_->selection;

    std::unordered_set<std::string> present;
    for (const auto& body : bodies) {
        present.insert(body.id);
    }
    for (auto it = impl_->bodies.begin(); it != impl_->bodies.end();) {
        if (present.contains(it->first)) {
            ++it;
            continue;
        }
        impl_->RemoveActors(it->second);
        it = impl_->bodies.erase(it);
        ++result.removed;
    }

    bool selectedBodyRebuilt = false;
    for (const auto& body : bodies) {
        const auto it = impl_->bodies.find(body.id);
        if (it != impl_->bodies.end() && it->second.source.Impl() == body.shape.Impl()) {
            it->second.faceRefs = body.faces;
            it->second.edgeRefs = body.edges;
            ++result.unchanged;
            continue;
        }
        if (it != impl_->bodies.end()) {
            impl_->RemoveActors(it->second);
            impl_->bodies.erase(it);
        }
        selectedBodyRebuilt = selectedBodyRebuilt || body.id == impl_->selection.bodyId;
        const TopoDS_Shape occt = CopyForDisplay(body.shape);
        if (occt.IsNull()) {
            continue;
        }
        impl_->bodies[body.id] = impl_->BuildEntry(body, occt);
        ++result.rebuilt;
    }

    impl_->UpdateGrid();
    if (!impl_->hasCamera && !impl_->bodies.empty()) {
        SetStandardView(StandardView::Isometric);
    }

    impl_->RevalidateSelection(selectedBodyRebuilt);
    result.selectionChanged = !(impl_->selection == selectionBefore);
    impl_->UpdateHighlightForSelection();
    return result;
}

void ModelScene::SetSketches(const std::vector<SketchGeometry>& sketches) {
    if (impl_->sketches == sketches) {
        return;
    }
    impl_->sketches = sketches;
    std::vector<std::vector<kernel::Vec3>> lines;
    for (const auto& sketch : sketches) {
        lines.insert(lines.end(), sketch.lines.begin(), sketch.lines.end());
    }
    impl_->sketchLines.SetLines(lines);
    impl_->sketchLines.actor->SetVisibility(lines.empty() ? 0 : 1);
}

void ModelScene::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    impl_->hidden = {bodyIds.begin(), bodyIds.end()};
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyDisplayMode(id, entry);
    }
    impl_->UpdateHighlightForSelection();
}

void ModelScene::SetStyle(SceneStyle style) {
    if (impl_->style == style) {
        return;
    }
    impl_->style = style;
    vtkRenderer* renderer = impl_->renderer;
    const bool isPaper = style == SceneStyle::Paper;
    if (isPaper) {
        renderer->GetBackground(impl_->backdrop[0]);
        renderer->GetBackground2(impl_->backdrop[1]);
        impl_->backdropGradient = renderer->GetGradientBackground();
        renderer->GradientBackgroundOff();
        renderer->SetBackground(0.945, 0.949, 0.957);
        impl_->UpdateGrid();
    } else {
        renderer->SetBackground(impl_->backdrop[0]);
        renderer->SetBackground2(impl_->backdrop[1]);
        renderer->SetGradientBackground(impl_->backdropGradient);
    }
    impl_->gridLines.actor->SetVisibility(isPaper ? 1 : 0);
    impl_->gridAxes.actor->SetVisibility(isPaper ? 1 : 0);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(entry);
    }
    impl_->UpdateHighlightForSelection();
}

SceneStyle ModelScene::Style() const noexcept {
    return impl_->style;
}

SelectionInfo ModelScene::Pick(double x, double y) {
    SelectionInfo result;
    if (impl_->bodies.empty()) {
        return result;
    }

    impl_->shapePicker->SetRenderer(impl_->renderer);

    // Pick edges first when directly over an edge, else pick faces.
    for (const auto& [bodyId, entry] : impl_->bodies) {
        impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, false);
        impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, !impl_->hidden.contains(bodyId));
    }
    impl_->shapePicker->Pick(x, y, 0.0, impl_->renderer);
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
            impl_->shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, !impl_->hidden.contains(bodyId));
        }
        impl_->shapePicker->Pick(x, y, 0.0, impl_->renderer);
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

    return result;
}

void ModelScene::SetSelection(const SelectionInfo& selection) {
    impl_->selection = selection;
    impl_->UpdateHighlightForSelection();
}

const SelectionInfo& ModelScene::Selection() const noexcept {
    return impl_->selection;
}

void ModelScene::SetDisplayMode(DisplayMode mode) {
    impl_->displayMode = mode;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyDisplayMode(id, entry);
    }
}

DisplayMode ModelScene::CurrentDisplayMode() const noexcept {
    return impl_->displayMode;
}

bool ModelScene::ApplyAppearance(const std::string& presetId) {
    const PbrMaterialSpec* preset = nullptr;
    if (!presetId.empty() && presetId != "default") {
        preset = FindMaterialPreset(presetId);
        if (!preset) {
            return false;
        }
    }
    impl_->appearance = preset;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(entry);
    }
    return true;
}

vtkScalarsToColors* ModelScene::ShowOverlay(
    const std::string& bodyId,
    const std::vector<double>& pointScalars) {
    const auto it = impl_->bodies.find(bodyId);
    if (it == impl_->bodies.end() || pointScalars.empty()) {
        return nullptr;
    }
    BodyRenderEntry& entry = it->second;
    entry.shadedMapper->Update();
    vtkPolyData* poly = vtkPolyData::SafeDownCast(entry.shadedMapper->GetInput());
    if (!poly) {
        return nullptr;
    }
    const vtkIdType numPts = poly->GetNumberOfPoints();
    if (pointScalars.size() != static_cast<std::size_t>(numPts)) {
        return nullptr; // Repeating or truncating values would draw a false result.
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
    entry.hasOverlay = true;
    return entry.shadedMapper->GetLookupTable();
}

void ModelScene::ClearOverlay() {
    for (auto& [id, entry] : impl_->bodies) {
        entry.shadedMapper->ScalarVisibilityOff();
        entry.hasOverlay = false;
    }
}

bool ModelScene::HasOverlay() const noexcept {
    return std::any_of(impl_->bodies.begin(), impl_->bodies.end(), [](const auto& body) {
        return body.second.hasOverlay;
    });
}

CameraState ModelScene::Camera() const {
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

void ModelScene::SetCamera(const CameraState& state) {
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
    // A camera set over an empty scene shows nothing yet, so the first bodies still get framed.
    impl_->hasCamera = impl_->hasCamera || !impl_->bodies.empty();
}

void ModelScene::SetStandardView(StandardView view) {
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
    impl_->hasCamera = true;
}

void ModelScene::FitAll() {
    impl_->renderer->ResetCamera();
    impl_->hasCamera = true;
}

void ModelScene::OrbitBy(double azimuthDegrees, double elevationDegrees) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Azimuth(azimuthDegrees);
    cam->Elevation(elevationDegrees);
    cam->OrthogonalizeViewUp();
    impl_->renderer->ResetCameraClippingRange();
}

void ModelScene::PanByPixels(double right, double up) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    const int height = impl_->renderer->GetSize()[1];
    if (!cam || height <= 0) {
        return;
    }
    const double visibleHeight = cam->GetParallelProjection()
                                     ? 2.0 * cam->GetParallelScale()
                                     : 2.0 * cam->GetDistance() *
                                           std::tan(vtkMath::RadiansFromDegrees(cam->GetViewAngle()) / 2.0);
    const double perPixel = visibleHeight / height;
    double xAxis[3]{};
    double yAxis[3]{};
    vtkMath::Cross(cam->GetDirectionOfProjection(), cam->GetViewUp(), xAxis);
    vtkMath::Normalize(xAxis);
    vtkMath::Cross(xAxis, cam->GetDirectionOfProjection(), yAxis);

    double focal[3]{};
    double position[3]{};
    cam->GetFocalPoint(focal);
    cam->GetPosition(position);
    for (int i = 0; i < 3; ++i) {
        const double shift = -(right * xAxis[i] + up * yAxis[i]) * perPixel;
        focal[i] += shift;
        position[i] += shift;
    }
    cam->SetFocalPoint(focal);
    cam->SetPosition(position);
    impl_->renderer->ResetCameraClippingRange();
}

void ModelScene::ZoomAt(double x, double y, double factor) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam || factor <= 0.01) {
        return;
    }
    if (cam->GetParallelProjection()) {
        cam->SetParallelScale(cam->GetParallelScale() / factor);
    } else {
        cam->Dolly(factor);
    }
    // Zooming moved the point away from the center of the view. Move it back.
    const int* size = impl_->renderer->GetSize();
    PanByPixels((x - size[0] / 2.0) * (1.0 - factor), (y - size[1] / 2.0) * (1.0 - factor));
}

bool ModelScene::HasCamera() const noexcept {
    return impl_->hasCamera;
}

vtkActor* ModelScene::BodyActor(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    return it == impl_->bodies.end() ? nullptr : it->second.shadedActor.Get();
}

} // namespace spark3d::viewport
