#include "spark3d/viewport/model_scene.hpp"

#include "actor_cut.hpp"
#include "annotation_layer.hpp"
#include "area_layer.hpp"
#include "bead_look.hpp"
#include "body_cut.hpp"
#include "body_groups.hpp"
#include "body_looks.hpp"
#include "cloud_layer.hpp"
#include "datum_layer.hpp"
#include "display_shape.hpp"
#include "face_actor.hpp"
#include "grid_layer.hpp"
#include "ground_layer.hpp"
#include "handle_layer.hpp"
#include "line_actor.hpp"
#include "line_layer.hpp"
#include "near_plane.hpp"
#include "painting_actor.hpp"
#include "part_layer.hpp"
#include "scene_marks.hpp"
#include "scene_picker.hpp"
#include "scene_state.hpp"
#include "section_handle.hpp"
#include "selection_highlight.hpp"
#include "shadow_maps.hpp"
#include "shared_looks.hpp"
#include "stand_in_layer.hpp"
#include "thread_look.hpp"
#include "view_styles.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <BRep_Tool.hxx>
#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IVtkTools_ShapeObject.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <vtkActor.h>
#include <vtkActor2D.h>
#include <vtkBoundingBox.h>
#include <vtkCamera.h>
#include <vtkCommand.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderStepsPass.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkTexture.h>
#include <vtkTranslucentPass.h>
#include <vtkTriangle.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spark3d::viewport {

namespace {

constexpr double kEmptyReach = 50.0; // How far a part without a body is shown around the origin, in mm

void ApplyCamera(vtkCamera& camera, const CameraState& state) {
    camera.SetPosition(state.position.data());
    camera.SetFocalPoint(state.focalPoint.data());
    camera.SetViewUp(state.viewUp.data());
    camera.SetParallelScale(state.parallelScale);
    camera.SetViewAngle(state.viewAngle);
    camera.SetParallelProjection(state.parallelProjection ? 1 : 0);
}

void ConfigurePolygonOffset() {
    // Prevent Z-fighting globally between shaded B-Rep faces, wireframe edges,
    // pick highlights, and co-located simulation overlays in the same vtkRenderer.
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(-1.5, -1.5);
}

/// Turns and moves something from the origin and the axes of the model to this place.
vtkSmartPointer<vtkMatrix4x4> MatrixOf(const kernel::Plane3& place) {
    const auto& [o, z, x] = place;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    auto matrix = vtkSmartPointer<vtkMatrix4x4>::New();
    int column = 0;
    for (const kernel::Vec3& axis : {x, y, z, o}) {
        matrix->SetElement(0, column, axis.x);
        matrix->SetElement(1, column, axis.y);
        matrix->SetElement(2, column, axis.z);
        ++column;
    }
    return matrix;
}

} // namespace

struct ModelScene::Impl : SceneState {
    SharedLooks sharedLooks;
    std::unique_ptr<BodyLooks> looks;
    std::unique_ptr<SelectionHighlight> highlight;
    std::unique_ptr<ScenePicker> picker;
    std::unordered_set<std::string> askedToHide;
    std::string replaced;
    std::vector<BodyShift> exploded;
    bool showsTrails = true; // Of the exploded view
    LineActor trails; // Of the exploded view
    std::vector<BodyRenderEntry> surroundings;
    std::vector<BodyRenderEntry> hanging; // On the pointer
    std::unique_ptr<HandleLayer> handles;

    LineActor sketchLines;
    LineActor previewLines; // Of a 3D sketch
    LineActor helperLines;
    LineActor chosenLines;
    LineActor guideDots;
    LineActor chosenDots;
    std::unique_ptr<AnnotationLayer> annotations;
    std::unique_ptr<DatumLayer> datums;
    std::unique_ptr<LineLayer> bodyLines;
    std::unique_ptr<BodyGroups> faceGroups;
    std::unique_ptr<BodyGroups> edgeGroups;
    std::unique_ptr<GroundLayer> ground;
    std::unique_ptr<CloudLayer> clouds;
    std::unique_ptr<PartLayer> coloredParts;
    std::unique_ptr<SectionHandle> handle;
    std::unique_ptr<ShadowMaps> maps;
    GroundAndShadows shadows;
    bool layersChanged = true; // The lines and the ground have to follow the bodies
    vtkSmartPointer<vtkTexture> paper;
    unsigned long beforeRender = 0;
    vtkSmartPointer<vtkActor> painting; // Null without one
    std::vector<drawing::ModelAnnotation> annotated; // What the layer shows without a stand-in
    std::unique_ptr<StandInLayer> standIn;
    std::unique_ptr<GridLayer> grid;
    bool datumsVisible = true;
    double backdrop[2][3]{};
    bool backdropGradient = false;

    SelectionInfo selection{};
    std::vector<SelectionInfo> items; // Everything selected. `selection` is the last one.

    SelectionInfo hover;
    SelectionFilter filter = SelectionFilter::FacesAndEdges;
    std::array<vtkSmartPointer<vtkActor2D>, 2> centerMark; // Null without one
    vtkSmartPointer<vtkActor> frames;                      // The same
    std::vector<kernel::Plane3> framePlaces;
    vtkSmartPointer<vtkActor> previewFrame;

    /// Replaces the axes in `actor`.
    void DrawFrames(vtkSmartPointer<vtkActor>& actor, const std::vector<kernel::Plane3>& places) {
        if (actor) {
            renderer->RemoveActor(actor);
            actor = nullptr;
        }
        if (places.empty()) {
            return;
        }
        vtkBoundingBox all;
        for (const auto& [id, entry] : bodies) {
            all.AddBounds(entry.shadedActor->GetBounds());
        }
        const double length = std::max(0.08 * (all.IsValid() ? all.GetDiagonalLength() : 0.0), 1.0);
        actor = MakeFrames(places, length);
        renderer->AddActor(actor);
    }
    IVtk_IdType nextShapeId = 1;
    bool hasCamera = false;
    bool originFramed = false; // Of a scene without bodies

    void AddLineActors() {
        sketchLines.actor->GetProperty()->SetColor(0.15, 0.39, 0.92);
        sketchLines.actor->GetProperty()->SetLineWidth(2.5);
        trails.actor->GetProperty()->SetColor(0.52, 0.58, 0.64);
        trails.actor->GetProperty()->SetLineWidth(1.5);
        previewLines.actor->GetProperty()->SetColor(0.08, 0.40, 0.85);
        previewLines.actor->GetProperty()->SetLineWidth(3.0);
        helperLines.actor->GetProperty()->SetColor(0.72, 0.43, 0.0);
        helperLines.actor->GetProperty()->SetLineWidth(1.5);
        chosenLines.actor->GetProperty()->SetColor(0.93, 0.45, 0.05);
        chosenLines.actor->GetProperty()->SetLineWidth(5.0);
        guideDots.actor->GetProperty()->SetColor(0.08, 0.40, 0.85);
        guideDots.actor->GetProperty()->SetPointSize(8.0);
        chosenDots.actor->GetProperty()->SetColor(0.93, 0.45, 0.05);
        chosenDots.actor->GetProperty()->SetPointSize(11.0);
        for (LineActor* line : {&previewLines, &helperLines, &chosenLines, &guideDots, &chosenDots}) {
            // In front of the body that they lie on or in
            line->mapper->SetResolveCoincidentTopologyToPolygonOffset();
            line->mapper->SetRelativeCoincidentTopologyLineOffsetParameters(0.0, -33000.0);
            line->mapper->SetRelativeCoincidentTopologyPointOffsetParameter(-33000.0);
            renderer->AddActor(line->actor);
        }
        grid = std::make_unique<GridLayer>(renderer);
        renderer->AddActor(sketchLines.actor);
        renderer->AddActor(trails.actor);
        standIn = std::make_unique<StandInLayer>(renderer);
    }

    void DrawSketches() {
        std::vector<std::vector<kernel::Vec3>> lines;
        for (const auto& sketch : sketches) {
            if (!hasStandIn && sketch.id != openSketch) {
                lines.insert(lines.end(), sketch.lines.begin(), sketch.lines.end());
            }
        }
        sketchLines.SetLines(lines);
        sketchLines.actor->SetVisibility(lines.empty() || !kinds.sketches ? 0 : 1);
    }

    void ShowDatumLayer() {
        datums->SetVisible(datumsVisible);
        datums->SetOriginVisible(style != SceneStyle::Paper); // The grid stands for it.
    }

    /// Makes the planes and axes of the origin a little larger than the model.
    void UpdateDatumReach() {
        kernel::Vec3 low{};
        kernel::Vec3 high{};
        for (const auto& [id, entry] : bodies) {
            const double* b = entry.shadedActor->GetMapper()->GetBounds();
            if (b && vtkMath::AreBoundsInitialized(b)) {
                low = {std::min(low.x, b[0]), std::min(low.y, b[2]), std::min(low.z, b[4])};
                high = {std::max(high.x, b[1]), std::max(high.y, b[3]), std::max(high.z, b[5])};
            }
        }
        const double size = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
        const double margin = size > 0.0 ? 0.2 * size : kEmptyReach;
        datums->SetReach({low.x - margin, low.y - margin, low.z - margin}, {high.x + margin, high.y + margin, high.z + margin});
    }

    /// Moves the camera so that the model fits in the view, or the origin when there is no model.
    void FitCamera() {
        datums->SetCounted(false);
        std::array<double, 6> box{};
        renderer->ComputeVisiblePropBounds(box.data());
        if (!vtkMath::AreBoundsInitialized(box.data())) {
            datums->SetCounted(true);
            renderer->ComputeVisiblePropBounds(box.data());
        }
        if (!vtkMath::AreBoundsInitialized(box.data())) { // An empty part on paper shows only the grid.
            box = {-kEmptyReach, kEmptyReach, -kEmptyReach, kEmptyReach, -kEmptyReach, kEmptyReach};
        }
        renderer->ResetCamera(box.data());
        datums->SetCounted(true); // Or the planes would be cut off where the model ends.
        renderer->ResetCameraClippingRange();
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
        if (const double seen = 0.25 * renderer->GetActiveCamera()->GetDistance(); bodies.empty() && seen > 10.0 * reach) {
            reach = seen; // An empty building is seen from far away.
        }
        grid->Fit(reach);
    }

    void CutBody(BodyRenderEntry& entry) {
        viewport::CutBody(entry, renderer, section.AsCut(), displayMode);
        layersChanged = true;
    }

    void RemoveActors(BodyRenderEntry& entry) {
        picker->Forget(entry);
        renderer->RemoveActor(entry.shadedActor);
        renderer->RemoveActor(entry.edgeActor);
        for (const auto& actor : entry.decalActors) {
            renderer->RemoveActor(actor);
        }
        RemoveCut(entry, renderer);
    }

    static void DrawRipples(BodyRenderEntry& entry) {
        if (entry.bead.empty()) {
            return;
        }
        entry.shadedMapper->Update();
        vtkPolyData* mesh = entry.shadedMapper->GetInput();
        std::vector<TopoDS_Face> faces;
        for (int i = 1; i <= entry.faceMap.Extent(); ++i) {
            faces.push_back(TopoDS::Face(entry.faceMap.FindKey(i)));
        }
        const auto rippled = WithRipples(mesh, entry.bead, faces, [&](const TopoDS_Face& face) { return entry.ivtkShape->GetSubShapeId(face); });
        if (rippled != mesh) {
            entry.shadedMapper->SetInputData(rippled);
            ShadeRipples(entry.shadedActor);
        }
    }

    void DrawThreads(BodyRenderEntry& entry) const {
        if (entry.threads.empty()) {
            return;
        }
        entry.shadedMapper->Update();
        vtkPolyData* mesh = entry.shadedMapper->GetInput();
        const auto faceOf = [&](int face) { return face >= 0 && face < entry.faceMap.Extent() ? TopoDS::Face(entry.faceMap.FindKey(face + 1)) : TopoDS_Face(); };
        const auto threaded = WithThreads(mesh, entry.threads, faceOf, [&](const TopoDS_Face& face) { return entry.ivtkShape->GetSubShapeId(face); });
        if (threaded != mesh) {
            entry.shadedMapper->SetInputData(threaded);
            ShadeThreads(entry.shadedActor);
        }
    }

    BodyRenderEntry BuildEntry(const BodyGeometry& body, const TopoDS_Shape& occt, const std::shared_ptr<const SharedLook>& shared = nullptr) {
        BodyRenderEntry entry;
        entry.shared = shared;
        entry.source = body.shape;
        entry.occtShape = occt;
        entry.isMesh = kernel::IsMesh(body.shape);
        entry.isSurface = !entry.isMesh && !TopExp_Explorer(occt, TopAbs_SOLID).More();
        entry.ivtkShape = new IVtkOCC_Shape(occt);
        entry.ivtkShape->SetId(nextShapeId++);
        TopExp::MapShapes(occt, TopAbs_FACE, entry.faceMap);
        TopExp::MapShapes(occt, TopAbs_EDGE, entry.edgeMap);
        TopExp::MapShapes(occt, TopAbs_VERTEX, entry.vertexMap);
        for (int i = 1; i <= entry.vertexMap.Extent(); ++i) {
            entry.corners.push_back(ToPoint(BRep_Tool::Pnt(TopoDS::Vertex(entry.vertexMap.FindKey(i)))));
        }
        entry.faceRefs = body.faces;
        entry.edgeRefs = body.edges;
        entry.threads = body.threads;
        entry.bead = body.bead;

        entry.dataSource = vtkSmartPointer<IVtkTools_ShapeDataSource>::New();
        entry.dataSource->SetShape(entry.ivtkShape);
        if (!shared) {
            entry.dataSource->Update();
        }

        entry.shadedMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        if (shared) {
            entry.shadedMapper->SetInputData(MovedMesh(shared->faces, kernel::OriginOf(body.shape)->place));
        } else {
            entry.shadedMapper->SetInputConnection(FacesOf(entry.dataSource, entry.isMesh)->GetOutputPort());
        }
        entry.shadedMapper->SetResolveCoincidentTopologyToPolygonOffset();
        entry.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);

        entry.shadedActor = vtkSmartPointer<FaceActor>::New();
        entry.shadedActor->SetMapper(entry.shadedMapper);
        DrawThreads(entry);
        DrawRipples(entry);
        looks->Apply(body.id, entry);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.shadedActor);

        entry.edgeMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        if (shared) {
            entry.edgeMapper->SetInputData(MovedMesh(shared->edges, kernel::OriginOf(body.shape)->place));
        } else {
            entry.edgeMapper->SetInputConnection(EdgesOf(entry.dataSource)->GetOutputPort());
        }
        entry.edgeMapper->SetResolveCoincidentTopologyToPolygonOffset();
        entry.edgeMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.5, -1.5);
        entry.edgeMapper->SetRelativeCoincidentTopologyLineOffsetParameters(-2.0, -2.0);

        entry.edgeActor = vtkSmartPointer<FaceActor>::New();
        entry.edgeActor->SetMapper(entry.edgeMapper);
        entry.edgeActor->GetProperty()->SetColor(0.12, 0.16, 0.22);
        entry.edgeActor->GetProperty()->SetLineWidth(1.25);
        entry.edgeActor->GetProperty()->SetLighting(false);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.edgeActor);

        ApplyDisplayMode(body.id, entry);
        looks->Fade(body.id, entry);
        renderer->AddActor(entry.shadedActor);
        renderer->AddActor(entry.edgeActor);
        CutBody(entry);
        return entry;
    }

    void ClearPreview() {
        datums->SetPreview(std::nullopt);
        for (auto& entry : preview) {
            renderer->RemoveActor(entry.shadedActor);
            renderer->RemoveActor(entry.edgeActor);
            RemoveCut(entry, renderer);
        }
        previewLines.actor->VisibilityOff();
        const bool hadPreview = !preview.empty();
        preview.clear();
        DrawFrames(previewFrame, {});
        if (hadPreview) {
            UpdateHighlightForSelection();
        }
        for (const auto& id : std::exchange(ghosts, {})) {
            if (const auto it = bodies.find(id); it != bodies.end()) {
                it->second.edgeActor->GetProperty()->SetOpacity(1.0);
                it->second.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
                looks->Apply(id, it->second);
                ApplyDisplayMode(id, it->second);
            }
        }
        layersChanged = true;
    }

    void MakeGhost(const std::string& id) {
        if (const auto it = bodies.find(id); it != bodies.end()) {
            it->second.shadedActor->GetProperty()->SetOpacity(0.18);
            it->second.edgeActor->GetProperty()->SetOpacity(0.35);
            // Behind the result, whose faces are mostly in the same place
            it->second.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.5, 8.0);
            ShowCut(it->second, false, displayMode);
            ghosts.push_back(id);
            looks->ShowDecals(id, it->second);
            layersChanged = true;
        }
    }

    /// Follows a selected face or edge to its new index. False when it is gone.
    bool Follow(SelectionInfo& item, bool bodyRebuilt) const {
        if (item.kind == SelectionKind::Area) {
            return areas->FaceOf(item) != nullptr;
        }
        if (item.kind == SelectionKind::Sketch) {
            return DrawnSketch(item.bodyId) != nullptr;
        }
        const auto it = bodies.find(item.bodyId);
        if (it == bodies.end()) {
            return false;
        }
        if (item.kind == SelectionKind::Body) {
            return true;
        }
        if (item.kind == SelectionKind::Vertex) {
            // Nothing says which corner of the new shape it is.
            return !bodyRebuilt && item.occtIndex >= 0 && item.occtIndex < it->second.vertexMap.Extent();
        }
        if (item.subId.empty()) {
            return !bodyRebuilt;
        }
        const auto follow = [&item](const auto& refs) {
            const auto ref = std::find_if(refs.begin(), refs.end(), [&item](const auto& r) {
                return r.id == item.subId && r.currentIndex >= 0;
            });
            if (ref != refs.end()) {
                item.occtIndex = ref->currentIndex;
            }
            return ref != refs.end();
        };
        return item.kind == SelectionKind::Face ? follow(it->second.faceRefs) : follow(it->second.edgeRefs);
    }

    void Select(std::vector<SelectionInfo> wanted) {
        items = std::move(wanted);
        std::erase_if(items, [](const auto& item) { return item.kind == SelectionKind::None; });
        selection = items.empty() ? SelectionInfo{} : items.back();
    }

    void ApplyDisplayMode(const std::string& bodyId, BodyRenderEntry& entry) {
        ApplyVisibility(bodyId, entry);
        looks->ShowDecals(bodyId, entry);
    }

    void ApplyVisibility(const std::string& bodyId, BodyRenderEntry& entry) {
        if (IsHidden(bodyId)) {
            entry.shadedActor->VisibilityOff();
            entry.edgeActor->VisibilityOff();
            ShowCut(entry, false, displayMode);
            return;
        }
        ShowCut(entry, true, displayMode);
        // While a result is shown, the other bodies are outlines too, so that they don't cover it.
        if (!replaced.empty()) {
            entry.shadedActor->VisibilityOff();
            entry.edgeActor->VisibilityOn();
            entry.edgeActor->GetProperty()->SetOpacity(0.35);
            ShowCut(entry, false, displayMode);
            return;
        }
        const StyleParts parts = PartsOf(displayMode);
        // The edges of a mesh say little, so its triangles are drawn when there are no faces.
        const bool showsTriangles = entry.isMesh && parts.faces == FaceLook::None && parts.hidden == HiddenLines::Solid;
        entry.shadedActor->VisibilityOn();
        entry.shadedActor->SetDrawn(parts.faces != FaceLook::None || showsTriangles);
        if (showsTriangles) {
            entry.shadedActor->GetProperty()->SetRepresentationToWireframe();
        } else {
            entry.shadedActor->GetProperty()->SetRepresentationToSurface();
        }
        entry.edgeActor->SetVisibility(parts.edges ? 1 : 0);
        ColorCut(entry, displayMode);
    }

    void UpdateHidden() {
        hidden = askedToHide;
        for (const auto& [id, entry] : bodies) {
            if (entry.isSurface && !kinds.surfaces) {
                hidden.insert(id);
            }
        }
        for (auto& [id, entry] : bodies) {
            ApplyDisplayMode(id, entry);
        }
    }

    void UpdateLayers() {
        const StyleParts parts = PartsOf(displayMode);
        std::vector<LineLayer::Body> lined;
        std::vector<vtkSmartPointer<FaceActor>> standing;
        const auto add = [&](BodyRenderEntry& entry, bool isGhost, bool isPreview) {
            if (entry.shadedActor->GetVisibility() == 0) {
                return;
            }
            if (!isGhost) {
                standing.push_back(entry.shadedActor);
            }
            if (!parts.outlines) {
                return;
            }
            entry.shadedMapper->Update();
            if (!entry.lines) {
                entry.edgeMapper->Update();
                entry.lines = std::make_shared<const BodyLines>(entry.edgeMapper->GetInput(), entry.shadedMapper->GetInput(), entry.isMesh);
            }
            LineLayer::Body body{entry.lines, entry.shadedActor};
            body.covers = !isGhost;
            body.opacity = isGhost ? 0.35 : 1.0;
            if (isPreview) {
                body.color = {0.02, 0.45, 0.72};
            }
            lined.push_back(std::move(body));
        };
        std::vector<vtkSmartPointer<FaceActor>> faces;
        std::vector<vtkSmartPointer<FaceActor>> edges;
        for (auto& [id, entry] : bodies) {
            faces.push_back(entry.shadedActor);
            edges.push_back(entry.edgeActor);
            add(entry, std::find(ghosts.begin(), ghosts.end(), id) != ghosts.end(), false);
        }
        for (auto& entry : preview) {
            if (!entry.isChange) {
                add(entry, false, true);
            }
        }
        faceGroups->Set(faces);
        edgeGroups->Set(edges);
        const Cut cut = section.AsCut();
        bodyLines->SetCut(cut);
        bodyLines->Set(std::move(lined), parts);
        const auto isCutAway = [this](const kernel::Vec3& p) { return section.IsCutAway({p.x, p.y, p.z}); };
        maps->SetBodies(standing, section.IsOn() ? isCutAway : std::function<bool(const kernel::Vec3&)>());
        ground->SetBodies(std::move(standing), cut, isCutAway);
        layersChanged = false;
    }

    /// The box around the bodies in the picture. Empty without one.
    [[nodiscard]] std::optional<std::array<double, 6>> ModelBox() const {
        std::optional<std::array<double, 6>> box;
        for (const auto& [id, entry] : bodies) {
            const double* b = IsHidden(id) ? nullptr : entry.shadedActor->GetBounds();
            if (!b || !vtkMath::AreBoundsInitialized(b)) {
                continue;
            }
            if (!box) {
                box = {b[0], b[1], b[2], b[3], b[4], b[5]};
            }
            for (std::size_t i = 0; i < 6; i += 2) {
                (*box)[i] = std::min((*box)[i], b[i]);
                (*box)[i + 1] = std::max((*box)[i + 1], b[i + 1]);
            }
        }
        return box;
    }

    void BeforeRender() {
        if (layersChanged) {
            UpdateLayers();
        }
        annotations->FaceCamera();
        bodyLines->BeforeRender();
        handle->BeforeRender();
        maps->Set(shadows.objectShadows, shadows.ambientShadows);
        maps->BeforeRender();
        RaiseNearPlane(renderer);
        if (ground->BeforeRender()) {
            MakeRoomForGround(renderer, ground->Box());
        }
        faceGroups->BeforeRender();
        edgeGroups->BeforeRender();
    }

    void UpdateHighlightForSelection() {
        highlight->ShowSelected(items);
    }

    void UpdateHover() {
        const bool selected = std::find(items.begin(), items.end(), hover) != items.end();
        highlight->ShowHover(selected ? std::vector<SelectionInfo>{} : std::vector{hover});
    }

    /// Takes the sketches that are no longer drawn out of the selection. True when there was one.
    bool DropLostSketches() {
        const auto isSketch = [](const SelectionInfo& item) { return item.kind == SelectionKind::Sketch; };
        const bool hadAny = isSketch(hover) || std::any_of(items.begin(), items.end(), isSketch);
        auto kept = items;
        std::erase_if(kept, [&](const SelectionInfo& item) { return isSketch(item) && !DrawnSketch(item.bodyId); });
        const bool changed = kept.size() != items.size();
        if (changed) {
            Select(std::move(kept));
        }
        if (hadAny) {
            if (isSketch(hover) && !DrawnSketch(hover.bodyId)) {
                hover = {};
            }
            UpdateHighlightForSelection(); // Their lines may have moved.
            UpdateHover();
        }
        return changed;
    }
};

void UseDirectBlending(vtkRenderer* renderer) {
    vtkNew<vtkTranslucentPass> blending;
    vtkNew<vtkRenderStepsPass> steps;
    steps->SetTranslucentPass(blending);
    renderer->SetPass(steps);
}

ModelScene::ModelScene(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    ConfigurePolygonOffset();
    EnsureMesher();
    impl_->renderer = renderer;
    impl_->annotations = std::make_unique<AnnotationLayer>(renderer);
    impl_->datums = std::make_unique<DatumLayer>(renderer);
    impl_->bodyLines = std::make_unique<LineLayer>(renderer);
    impl_->faceGroups = std::make_unique<BodyGroups>(renderer);
    impl_->edgeGroups = std::make_unique<BodyGroups>(renderer);
    impl_->ground = std::make_unique<GroundLayer>(renderer);
    impl_->clouds = std::make_unique<CloudLayer>(renderer);
    impl_->coloredParts = std::make_unique<PartLayer>(renderer);
    impl_->handle = std::make_unique<SectionHandle>(renderer);
    impl_->maps = std::make_unique<ShadowMaps>(renderer);
    impl_->beforeRender = renderer->AddObserver(vtkCommand::StartEvent, impl_.get(), &Impl::BeforeRender);
    impl_->handles = std::make_unique<HandleLayer>(renderer);
    impl_->areas = std::make_unique<AreaLayer>(renderer);
    impl_->looks = std::make_unique<BodyLooks>(*impl_);
    impl_->picker = std::make_unique<ScenePicker>(*impl_);
    impl_->highlight = std::make_unique<SelectionHighlight>(*impl_);
    impl_->AddLineActors();
}

ModelScene::~ModelScene() {
    impl_->renderer->RemoveObserver(impl_->beforeRender);
}

SceneSyncResult ModelScene::Sync(const std::vector<BodyGeometry>& bodies) {
    ClearPreview();
    SceneSyncResult result;
    const std::vector<SelectionInfo> selectedBefore = impl_->items;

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

    std::unordered_set<std::string> rebuilt;
    for (const auto& body : bodies) {
        const auto it = impl_->bodies.find(body.id);
        if (it != impl_->bodies.end() && it->second.source.Impl() == body.shape.Impl() && it->second.threads == body.threads) {
            it->second.faceRefs = body.faces;
            it->second.edgeRefs = body.edges;
            ++result.unchanged;
            continue;
        }
        if (it != impl_->bodies.end()) {
            impl_->RemoveActors(it->second);
            impl_->bodies.erase(it);
        }
        rebuilt.insert(body.id);
        const auto shared = impl_->sharedLooks.Of(body);
        const TopoDS_Shape occt = shared         ? shared->occtShape.Moved(TopLoc_Location(kernel::OriginOf(body.shape)->place))
                                  : body.display ? kernel::OcctShape(body.display)
                                                 : CopyForDisplay(body.shape);
        if (occt.IsNull()) {
            continue;
        }
        auto entry = impl_->BuildEntry(body, occt, shared);
        impl_->picker->MakePickable(entry);
        impl_->bodies[body.id] = std::move(entry);
        ++result.rebuilt;
    }

    impl_->sharedLooks.DropUnused();

    impl_->layersChanged = true;
    impl_->UpdateHidden();
    impl_->UpdateGrid();
    impl_->UpdateDatumReach();
    if (!impl_->hasCamera && !impl_->bodies.empty()) {
        SetStandardView(StandardView::Isometric);
    }

    std::vector<SelectionInfo> kept;
    for (auto item : impl_->items) {
        if (impl_->Follow(item, rebuilt.contains(item.bodyId))) {
            kept.push_back(std::move(item));
        }
    }
    if (result.rebuilt + result.removed > 0 || kept.size() != impl_->items.size()) {
        SetHover({}); // Its outline may show the old shape.
    }
    impl_->Select(std::move(kept));
    result.selectionChanged = impl_->items != selectedBefore;
    SetBodyShifts({}); // Also places the new actors of an exploded view.
    impl_->UpdateHighlightForSelection();
    if (!impl_->framePlaces.empty()) {
        impl_->DrawFrames(impl_->frames, impl_->framePlaces); // As long as the model needs it
    }
    return result;
}

bool ModelScene::SetSketches(const std::vector<SketchGeometry>& sketches) {
    if (impl_->sketches == sketches) {
        return false;
    }
    impl_->sketches = sketches;
    impl_->DrawSketches();
    return impl_->DropLostSketches();
}

void ModelScene::SetPointClouds(const std::vector<PointCloudGeometry>& clouds) {
    impl_->clouds->Set(clouds);
}

void ModelScene::SetColoredParts(const ColoredParts& parts) {
    impl_->coloredParts->Set(parts);
}

std::string ModelScene::ColoredPartAt(double x, double y) const {
    return impl_->coloredParts->PartAt(x, y);
}

void ModelScene::SetGuides(const Guides& guides) {
    impl_->guideDots.SetDots(guides.points);
    impl_->chosenDots.SetDots(guides.chosenPoints);
    impl_->chosenLines.SetLines(guides.chosenLines);
    impl_->helperLines.SetLines(guides.helperLines);
    impl_->guideDots.actor->SetVisibility(!guides.points.empty());
    impl_->chosenDots.actor->SetVisibility(!guides.chosenPoints.empty());
    impl_->chosenLines.actor->SetVisibility(!guides.chosenLines.empty());
    impl_->helperLines.actor->SetVisibility(!guides.helperLines.empty());
}

void ModelScene::SetAreas(const std::vector<AreaGeometry>& areas) {
    if (areas.empty() && impl_->areas->Areas().empty()) {
        return;
    }
    impl_->areas->Set(areas);
    impl_->UpdateHighlightForSelection();
}

HandleLayer& ModelScene::Handles() noexcept {
    return *impl_->handles;
}

void ModelScene::SetOpenSketch(const std::string& id) {
    if (impl_->openSketch != id) {
        impl_->openSketch = id;
        impl_->DrawSketches();
        impl_->UpdateHighlightForSelection(); // An open sketch has no outline.
        impl_->UpdateHover();
    }
}

void ModelScene::SetAnnotations(const std::vector<drawing::ModelAnnotation>& annotations) {
    impl_->annotated = annotations;
    impl_->annotations->Set(impl_->hasStandIn ? std::vector<drawing::ModelAnnotation>{} : annotations);
}

void ModelScene::SelectAnnotation(int id) {
    impl_->annotations->Select(id);
}

int ModelScene::PickAnnotation(double x, double y) {
    const auto hit = impl_->annotations->Pick(x, y, 2.0 * impl_->pickRadius);
    if (hit.id == 0) {
        return 0;
    }
    const auto at = impl_->annotations->OnPlane(hit.id, x, y);
    const auto body = impl_->picker->CastRay(x, y, false);
    if (!at || !body.any || impl_->SeesThrough()) {
        return hit.id;
    }
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    impl_->renderer->GetActiveCamera()->GetPosition(eye.data());
    impl_->renderer->GetActiveCamera()->GetDirectionOfProjection(forward.data());
    const double depth = (at->x - eye[0]) * forward[0] + (at->y - eye[1]) * forward[1] + (at->z - eye[2]) * forward[2];
    return depth - body.depth > 0.002 * std::abs(body.depth) ? 0 : hit.id;
}

void ModelScene::SetDatums(const std::vector<document::Datum>& datums) {
    impl_->datums->Set(datums);
    if (!impl_->hasCamera && impl_->bodies.empty() && !std::exchange(impl_->originFramed, true)) {
        SetStandardView(StandardView::Isometric);
        impl_->hasCamera = false; // The first bodies still get framed.
    }
}

void ModelScene::SetChoosingPlane(bool on) {
    impl_->datums->SetChoosing(on);
}

void ModelScene::SetGridPlane(const kernel::Plane3& plane) {
    impl_->grid->SetPlane(plane);
    impl_->UpdateGrid();
}

void ModelScene::SetDatumsVisible(bool on) {
    impl_->datumsVisible = on;
    impl_->ShowDatumLayer();
}

bool ModelScene::DatumsVisible() const noexcept {
    return impl_->datumsVisible;
}

void ModelScene::SelectDatum(const std::string& id) {
    impl_->datums->Select(id);
}

const std::string& ModelScene::SelectedDatum() const noexcept {
    return impl_->datums->Selected();
}

bool ModelScene::SetDatumHover(const std::string& id) {
    return impl_->datums->SetHover(id);
}

bool ModelScene::IsDatumDrawn(const std::string& id) const {
    return impl_->datums->IsDrawn(id);
}

std::string ModelScene::PickDatum(double x, double y, const SelectionInfo& item) {
    if (item.kind == SelectionKind::Edge || item.kind == SelectionKind::Vertex || item.kind == SelectionKind::Sketch) {
        return {}; // An axis often runs along one.
    }
    const auto hit = impl_->datums->Pick(x, y, 2.0 * impl_->pickRadius);
    if (hit.id.empty()) {
        return {};
    }
    const auto body = impl_->picker->CastRay(x, y, false);
    if (!body.any) {
        return hit.id;
    }
    // Through a plane one sees the model, and means that.
    return hit.onLine && hit.depth < body.depth - 0.002 * std::abs(body.depth) ? hit.id : std::string();
}

std::optional<kernel::Vec3> ModelScene::OnAnnotationPlane(int id, double x, double y) const {
    return impl_->annotations->OnPlane(id, x, y);
}

void ModelScene::ShowPreview(const document::FeaturePreview& preview) {
    using kernel::BooleanOp;
    impl_->ClearPreview();
    const auto add = [this](const kernel::Shape& source, const std::string& id) -> BodyRenderEntry* {
        const TopoDS_Shape shape = CopyForDisplay(source);
        if (shape.IsNull()) {
            return nullptr;
        }
        auto entry = impl_->BuildEntry({id, source, {}, {}, {}}, shape);
        entry.shadedActor->PickableOff();
        entry.edgeActor->PickableOff();
        entry.edgeActor->GetProperty()->SetColor(0.02, 0.45, 0.72);
        impl_->preview.push_back(std::move(entry));
        return &impl_->preview.back();
    };
    for (const auto& body : preview.bodies) {
        const bool isNew = !impl_->bodies.contains(body.id);
        impl_->MakeGhost(body.id);
        if (auto* entry = add(body.shape, body.id); entry && isNew) {
            entry->tint = {0.93, 0.82, 0.52};
            entry->shadedActor->GetProperty()->SetColor(entry->tint->data());
        }
    }
    for (const auto& change : preview.changes) {
        auto* entry = add(change.shape, {});
        if (!entry) {
            continue;
        }
        const std::array<double, 3> color = change.op == BooleanOp::Fuse  ? std::array{0.20, 0.72, 0.30}
                                            : change.op == BooleanOp::Cut ? std::array{0.88, 0.20, 0.16}
                                                                          : std::array{0.16, 0.42, 0.90};
        // Over the result, whose faces often lie in the same place
        entry->shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.0, -1.0);
        entry->isChange = true;
        ShadeFaces(entry->shadedActor, FaceLook::Plain);
        entry->shadedActor->SetDrawn(true); // In a wireframe too
        entry->edgeActor->VisibilityOn();
        vtkProperty* look = entry->shadedActor->GetProperty();
        look->SetRepresentationToSurface();
        look->SetInterpolationToGouraud();
        look->SetColor(color[0], color[1], color[2]);
        look->SetAmbient(0.35);
        look->SetDiffuse(0.65);
        look->SetOpacity(0.45);
        entry->edgeActor->GetProperty()->SetColor(0.7 * color[0], 0.7 * color[1], 0.7 * color[2]);
        if (change.op == BooleanOp::Cut) {
            // In front of the body, which would hide most of it
            for (auto* mapper : {entry->shadedActor->GetMapper(), entry->edgeActor->GetMapper()}) {
                mapper->SetResolveCoincidentTopologyToPolygonOffset();
                mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(0.0, -33000.0);
                mapper->SetRelativeCoincidentTopologyLineOffsetParameters(0.0, -33000.0);
            }
        }
    }
    for (const auto& id : preview.removedBodyIds) {
        impl_->MakeGhost(id);
    }
    if (preview.jointOrigin) {
        impl_->DrawFrames(impl_->previewFrame, {*preview.jointOrigin});
    }
    if (!preview.lines.empty()) {
        impl_->previewLines.SetLines(preview.lines);
        impl_->previewLines.actor->VisibilityOn();
    }
    if (preview.place) {
        using document::DatumKind;
        using document::FeatureType;
        const auto kind = preview.type == FeatureType::WorkPlane  ? DatumKind::Plane
                          : preview.type == FeatureType::WorkAxis ? DatumKind::Axis
                                                                  : DatumKind::Point;
        impl_->datums->SetPreview(document::Datum{"preview", {}, kind, *preview.place, true});
    }
    impl_->layersChanged = true;
    impl_->UpdateHighlightForSelection();
    if (!impl_->hasCamera && !impl_->preview.empty()) {
        SetStandardView(StandardView::Isometric); // The first body of the document
    }
}

void ModelScene::SetFrames(const std::vector<kernel::Plane3>& frames) {
    impl_->framePlaces = frames;
    impl_->DrawFrames(impl_->frames, frames);
}

void ModelScene::SetSurroundings(const std::vector<kernel::Shape>& shapes) {
    for (auto& entry : impl_->surroundings) {
        impl_->renderer->RemoveActor(entry.shadedActor);
        impl_->renderer->RemoveActor(entry.edgeActor);
        RemoveCut(entry, impl_->renderer);
    }
    impl_->surroundings.clear();
    for (const auto& shape : shapes) {
        const TopoDS_Shape occt = CopyForDisplay(shape);
        if (occt.IsNull()) {
            continue;
        }
        auto entry = impl_->BuildEntry({{}, shape, {}, {}, {}}, occt);
        entry.shadedActor->PickableOff();
        entry.edgeActor->PickableOff();
        entry.shadedActor->GetProperty()->SetColor(0.72, 0.76, 0.82);
        entry.shadedActor->GetProperty()->SetOpacity(0.22);
        entry.edgeActor->GetProperty()->SetOpacity(0.35);
        impl_->surroundings.push_back(std::move(entry));
    }
}

void ModelScene::SetHanging(const std::vector<kernel::Shape>& shapes, const kernel::Plane3& place) {
    for (auto& entry : impl_->hanging) {
        impl_->renderer->RemoveActor(entry.shadedActor);
        impl_->renderer->RemoveActor(entry.edgeActor);
        RemoveCut(entry, impl_->renderer);
    }
    impl_->hanging.clear();
    for (const auto& shape : shapes) {
        const TopoDS_Shape occt = CopyForDisplay(shape);
        if (occt.IsNull()) {
            continue;
        }
        auto entry = impl_->BuildEntry({{}, shape, {}, {}, {}}, occt);
        entry.shadedActor->PickableOff();
        entry.edgeActor->PickableOff();
        entry.shadedActor->GetProperty()->SetOpacity(0.7);
        impl_->hanging.push_back(std::move(entry));
    }
    MoveHanging(place);
}

void ModelScene::MoveHanging(const kernel::Plane3& place) {
    if (impl_->hanging.empty()) {
        return;
    }
    impl_->layersChanged = true;
    const auto matrix = MatrixOf(place);
    for (auto& entry : impl_->hanging) {
        entry.shadedActor->SetUserMatrix(matrix);
        entry.edgeActor->SetUserMatrix(matrix);
    }
}

void ModelScene::ClearPreview() {
    impl_->ClearPreview();
}

void ModelScene::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    impl_->askedToHide = {bodyIds.begin(), bodyIds.end()};
    impl_->UpdateHidden();
    impl_->layersChanged = true;
    impl_->UpdateHighlightForSelection();
}

std::vector<std::string> ModelScene::HiddenBodies() const {
    std::vector<std::string> ids(impl_->askedToHide.begin(), impl_->askedToHide.end());
    std::sort(ids.begin(), ids.end());
    return ids;
}

void ModelScene::SetReplacedBody(const std::string& bodyId) {
    if (impl_->replaced == bodyId) {
        return;
    }
    impl_->replaced = bodyId;
    impl_->layersChanged = true;
    for (auto& [id, entry] : impl_->bodies) {
        entry.edgeActor->GetProperty()->SetOpacity(1.0);
        impl_->ApplyDisplayMode(id, entry);
    }
}

void ModelScene::SetExplodedView(const std::vector<BodyShift>& shifts, bool trails) {
    impl_->exploded = shifts;
    impl_->showsTrails = trails;
    SetBodyShifts({});
}

void ModelScene::SetBodyShifts(const std::vector<BodyShift>& wanted) {
    const auto& shifts = wanted.empty() ? impl_->exploded : wanted;
    const auto place = [this](const std::string& id, vtkMatrix4x4* matrix) {
        if (const auto it = impl_->bodies.find(id); it != impl_->bodies.end()) {
            for (vtkActor* actor : std::initializer_list<vtkActor*>{it->second.shadedActor.Get(), it->second.edgeActor.Get(), it->second.cutActor.Get(), it->second.cutBorder.Get()}) {
                if (actor) {
                    actor->SetUserMatrix(matrix);
                }
            }
            for (const auto& actor : it->second.decalActors) {
                actor->SetUserMatrix(matrix);
            }
        }
    };
    if (shifts.empty() && impl_->shifted.empty()) {
        return;
    }
    impl_->layersChanged = true;
    for (const auto& [id, motion] : impl_->shifted) {
        place(id, nullptr);
    }
    impl_->shifted.clear();
    for (const auto& shift : shifts) {
        const auto& [o, z, x] = shift.motion;
        const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
        place(shift.bodyId, MatrixOf(shift.motion));
        gp_Trsf motion;
        motion.SetValues(x.x, y.x, z.x, o.x, x.y, y.y, z.y, o.y, x.z, y.z, z.z, o.z);
        impl_->shifted[shift.bodyId] = motion;
    }
    std::vector<std::vector<kernel::Vec3>> trails;
    for (const auto& shift : impl_->exploded) {
        const auto body = impl_->bodies.find(shift.bodyId);
        if (!impl_->showsTrails || body == impl_->bodies.end() || impl_->IsHidden(shift.bodyId)) {
            continue;
        }
        const auto* box = body->second.shadedActor->GetMapper()->GetBounds(); // Not moved
        const kernel::Vec3 from{0.5 * (box[0] + box[1]), 0.5 * (box[2] + box[3]), 0.5 * (box[4] + box[5])};
        const gp_Pnt to = gp_Pnt(from.x, from.y, from.z).Transformed(impl_->shifted[shift.bodyId]);
        trails.push_back({from, {to.X(), to.Y(), to.Z()}});
    }
    impl_->trails.SetLines(trails);
    impl_->trails.actor->SetVisibility(trails.empty() ? 0 : 1);
    impl_->UpdateHighlightForSelection();
    impl_->UpdateHover();
}

std::optional<std::pair<std::string, kernel::Vec3>> ModelScene::BodyPointAt(double x, double y) const {
    const auto hit = impl_->picker->CastRay(x, y, false);
    if (hit.item.kind == SelectionKind::None) {
        return std::nullopt;
    }
    return std::pair{hit.item.bodyId, kernel::Vec3{hit.point.X(), hit.point.Y(), hit.point.Z()}};
}

kernel::Vec3 ModelScene::PointAtDepthOf(double x, double y, const kernel::Vec3& depth) const {
    vtkRenderer* renderer = impl_->renderer;
    std::array<double, 3> display{};
    renderer->SetWorldPoint(depth.x, depth.y, depth.z, 1.0);
    renderer->WorldToDisplay();
    renderer->GetDisplayPoint(display.data());
    std::array<double, 4> at{};
    renderer->SetDisplayPoint(x, y, display[2]);
    renderer->DisplayToWorld();
    renderer->GetWorldPoint(at.data());
    return {at[0] / at[3], at[1] / at[3], at[2] / at[3]};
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
    impl_->ShowDatumLayer();
    impl_->grid->SetVisible(isPaper);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->looks->Apply(id, entry);
    }
    impl_->UpdateHighlightForSelection();
}

void ModelScene::SetFinishLight(LightingPreset preset) {
    if (!impl_->looks->SetFinishLight(preset)) {
        return;
    }
    for (auto& [id, entry] : impl_->bodies) {
        impl_->looks->Apply(id, entry);
    }
    impl_->UpdateHighlightForSelection();
}

SceneStyle ModelScene::Style() const noexcept {
    return impl_->style;
}

void ModelScene::SetSection(const std::optional<kernel::Plane3>& plane) {
    SetSectionView(plane ? std::optional(SectionView{SectionView::Kind::Half, *plane}) : std::nullopt);
}

void ModelScene::SetSectionView(const std::optional<SectionView>& view) {
    impl_->section.Set(view);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->CutBody(entry);
        impl_->ApplyDisplayMode(id, entry);
    }
    for (auto* others : {&impl_->preview, &impl_->surroundings}) {
        for (auto& entry : *others) {
            impl_->CutBody(entry);
        }
    }
    const Cut cut = impl_->section.AsCut();
    impl_->highlight->SetCut(cut);
    impl_->annotations->SetCut(cut);
    impl_->clouds->SetCut(cut);
    impl_->coloredParts->SetCut(cut);
    if (impl_->shifted.empty()) {
        return;
    }
    for (auto& [id, entry] : impl_->bodies) {
        if (entry.cutActor) {
            entry.cutActor->SetUserMatrix(entry.shadedActor->GetUserMatrix());
            entry.cutBorder->SetUserMatrix(entry.shadedActor->GetUserMatrix());
        }
    }
}

const std::optional<SectionView>& ModelScene::CurrentSectionView() const noexcept {
    return impl_->section.View();
}

const std::optional<kernel::Plane3>& ModelScene::Section() const noexcept {
    return impl_->section.First();
}

void ModelScene::SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns) {
    const auto box = impl_->ModelBox();
    if (!plane || !box) {
        impl_->handle->Set(std::nullopt, turns, 0.0);
        return;
    }
    // The handle belongs in the middle of the model, wherever the plane has its origin.
    const auto& b = *box;
    const kernel::Vec3 middle{0.5 * (b[0] + b[1]), 0.5 * (b[2] + b[3]), 0.5 * (b[4] + b[5])};
    kernel::Plane3 placed = *plane;
    const auto& [o, n, x] = *plane;
    const double away = (middle.x - o.x) * n.x + (middle.y - o.y) * n.y + (middle.z - o.z) * n.z;
    placed.origin = {middle.x - away * n.x, middle.y - away * n.y, middle.z - away * n.z};
    impl_->handle->Set(placed, turns, 1.1 * std::hypot(b[1] - b[0], b[3] - b[2], b[5] - b[4]));
}

SectionGrip ModelScene::PickSectionHandle(double x, double y) const {
    return impl_->handle->Pick(x, y, 4.0 * impl_->pickRadius);
}

bool ModelScene::SetSectionHandleHover(SectionGrip grip) {
    return impl_->handle->SetHover(grip);
}

std::optional<double> ModelScene::SectionDrag(const kernel::Plane3& start, SectionGrip grip, const std::array<double, 2>& from,
                                              const std::array<double, 2>& to) const {
    return DragOfSection(impl_->renderer, start, grip, from, to);
}

bool ModelScene::SetObjectVisibility(const ObjectVisibility& kinds) {
    impl_->kinds = kinds;
    impl_->UpdateHidden();
    impl_->layersChanged = true;
    impl_->DrawSketches();
    impl_->datums->SetKinds(kinds);
    impl_->annotations->SetShown(kinds.annotations, kinds.welds);
    const bool lost = impl_->DropLostSketches();
    impl_->UpdateHighlightForSelection();
    return lost;
}

const ObjectVisibility& ModelScene::CurrentObjectVisibility() const noexcept {
    return impl_->kinds;
}

void ModelScene::SetGroundAndShadows(const GroundAndShadows& wanted) {
    impl_->shadows = wanted;
    impl_->ground->Set(wanted);
}

const GroundAndShadows& ModelScene::CurrentGroundAndShadows() const noexcept {
    return impl_->shadows;
}

double ModelScene::CutArea(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    if (it == impl_->bodies.end() || !it->second.cutActor) {
        return 0.0;
    }
    auto* cut = vtkPolyData::SafeDownCast(it->second.cutActor->GetMapper()->GetInputDataObject(0, 0));
    double area = 0.0;
    for (vtkIdType i = 0; i < cut->GetNumberOfCells(); ++i) {
        if (auto* triangle = vtkTriangle::SafeDownCast(cut->GetCell(i))) {
            area += triangle->ComputeArea();
        }
    }
    return area;
}

void ModelScene::SetPickRadius(double pixels) {
    impl_->picker->SetRadius(pixels);
}

SelectionInfo ModelScene::Pick(double x, double y) {
    return Pick(x, y, impl_->filter);
}

SelectionInfo ModelScene::Pick(double x, double y, SelectionFilter filter) {
    return impl_->picker->Pick(x, y, filter);
}

std::vector<SelectionInfo> ModelScene::ItemsUnder(double x, double y, SelectionFilter filter) {
    return impl_->picker->Under(x, y, filter);
}

std::vector<SelectionInfo> ModelScene::ItemsInWindow(double x0, double y0, double x1, double y1, bool touching,
                                                     SelectionFilter filter) {
    return impl_->picker->InWindow({std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)}, touching, filter);
}

std::optional<kernel::Vec3> ModelScene::VertexPoint(const SelectionInfo& item) const {
    const auto at = impl_->CornerPoint(item);
    return at ? std::optional(kernel::Vec3{(*at)[0], (*at)[1], (*at)[2]}) : std::nullopt;
}

void ModelScene::SetSelection(const SelectionInfo& selection) {
    SetSelectedItems({selection});
}

void ModelScene::ToggleSelection(const SelectionInfo& item) {
    if (item.kind != SelectionKind::None) {
        SetSelectedItems(Toggled(impl_->items, item));
    }
}

void ModelScene::SetSelectedItems(const std::vector<SelectionInfo>& items) {
    impl_->Select(items);
    impl_->UpdateHighlightForSelection();
    impl_->UpdateHover();
}

const std::vector<SelectionInfo>& ModelScene::SelectedItems() const noexcept {
    return impl_->items;
}

void ModelScene::SetSelectionFilter(SelectionFilter filter) {
    impl_->filter = filter;
}

SelectionFilter ModelScene::CurrentSelectionFilter() const noexcept {
    return impl_->filter;
}

bool ModelScene::SetHover(const SelectionInfo& item) {
    if (impl_->hover == item) {
        return false;
    }
    impl_->hover = item;
    impl_->UpdateHover();
    return true;
}

const SelectionInfo& ModelScene::Hover() const noexcept {
    return impl_->hover;
}

const SelectionInfo& ModelScene::Selection() const noexcept {
    return impl_->selection;
}

void ModelScene::SetDisplayMode(DisplayMode mode) {
    if (impl_->displayMode == mode) {
        return;
    }
    impl_->displayMode = mode;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->looks->Apply(id, entry);
        impl_->ApplyDisplayMode(id, entry);
    }
    for (auto& entry : impl_->preview) {
        if (entry.isChange) {
            continue;
        }
        impl_->looks->Apply({}, entry);
        if (entry.tint) {
            entry.shadedActor->GetProperty()->SetColor(entry.tint->data());
        }
        impl_->ApplyDisplayMode({}, entry);
    }
    const auto ghosts = std::exchange(impl_->ghosts, {});
    for (const auto& id : ghosts) {
        impl_->MakeGhost(id);
    }
    impl_->layersChanged = true;
    const bool onPaper = PartsOf(mode).paper;
    if (onPaper && !impl_->paper) {
        impl_->paper = MakePaper();
    }
    if (impl_->paper) {
        impl_->renderer->SetBackgroundTexture(onPaper ? impl_->paper.Get() : nullptr);
        impl_->renderer->SetTexturedBackground(onPaper);
    }
}

DisplayMode ModelScene::CurrentDisplayMode() const noexcept {
    return impl_->displayMode;
}

void ModelScene::SetBodyLooks(const std::vector<BodyLook>& looks) {
    impl_->looks->Set(looks);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->looks->Apply(id, entry);
    }
    for (const auto& id : std::vector<std::string>(impl_->ghosts)) {
        impl_->MakeGhost(id); // It lost its see-through look.
    }
}

void ModelScene::SetCenterMark(const std::optional<kernel::Vec3>& at) {
    for (auto& actor : impl_->centerMark) {
        if (actor) {
            impl_->renderer->RemoveViewProp(actor);
            actor = nullptr;
        }
    }
    if (!at) {
        return;
    }
    // Pixels, more of them on a sharp screen
    auto* window = impl_->renderer->GetRenderWindow();
    const double radius = 9.0 * std::max(1.0, window ? window->GetDPI() / 72.0 : 1.0);
    impl_->centerMark = MakeCenterMark(*at, radius);
    for (const auto& actor : impl_->centerMark) {
        impl_->renderer->AddViewProp(actor);
    }
}

bool ModelScene::ApplyAppearance(const std::string& presetId) {
    const PbrMaterialSpec* preset = nullptr;
    if (!presetId.empty() && presetId != "default") {
        preset = FindMaterialPreset(presetId);
        if (!preset) {
            return false;
        }
    }
    impl_->looks->SetAppearance(preset);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->looks->Apply(id, entry);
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

    entry.shadedMapper->SetScalarModeToDefault();
    entry.shadedMapper->SetColorModeToDefault();
    entry.shadedMapper->SetLookupTable(lut);
    entry.shadedMapper->SetScalarRange(range);
    entry.shadedMapper->ScalarVisibilityOn();
    entry.hasOverlay = true;
    impl_->looks->ShowDecals(bodyId, entry);
    return entry.shadedMapper->GetLookupTable();
}

void ModelScene::ClearOverlay() {
    for (auto& [id, entry] : impl_->bodies) {
        entry.shadedMapper->ScalarVisibilityOff();
        entry.hasOverlay = false;
        impl_->looks->PaintFaces(id, entry);
        impl_->looks->ShowDecals(id, entry);
    }
}

bool ModelScene::HasOverlay() const noexcept {
    return std::any_of(impl_->bodies.begin(), impl_->bodies.end(), [](const auto& body) {
        return body.second.hasOverlay;
    });
}

void ModelScene::SetPainting(const std::optional<Painting>& painting) {
    if (impl_->painting) {
        impl_->renderer->RemoveActor(impl_->painting);
        impl_->painting = nullptr;
    }
    if (painting) {
        impl_->painting = MakePainting(*painting);
    }
    if (impl_->painting) {
        impl_->renderer->AddActor(impl_->painting);
    }
}

void ModelScene::SetStandIn(const std::optional<StandIn>& standIn) {
    Impl& own = *impl_;
    const auto body = standIn ? own.bodies.find(standIn->bodyId) : own.bodies.end();
    own.standIn->Set(standIn, body == own.bodies.end() ? nullptr : &body->second);
    own.hasStandIn = own.standIn->IsShown();
    own.layersChanged = true;
    own.DrawSketches();
    SetAnnotations(std::vector<drawing::ModelAnnotation>(own.annotated));
    SetHover({});
    for (auto& [id, entry] : own.bodies) {
        own.ApplyDisplayMode(id, entry);
    }
    own.UpdateHighlightForSelection();
}

void ModelScene::MoveStandIn(
    const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals) {
    impl_->standIn->Move(points, normals);
}

bool ModelScene::HasStandIn() const noexcept {
    return impl_->hasStandIn;
}

bool ModelScene::HasPainting() const noexcept {
    return impl_->painting != nullptr;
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
    ApplyCamera(*cam, state);
    impl_->renderer->ResetCameraClippingRange();
    if (impl_->bodies.empty()) {
        impl_->UpdateGrid();
    }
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
    impl_->FitCamera();
    impl_->hasCamera = true;
}

void ModelScene::FitAll() {
    impl_->FitCamera();
    impl_->hasCamera = true;
}

std::optional<kernel::BoundingBox> ModelScene::VisibleBox() const {
    std::array<double, 6> box{};
    impl_->datums->SetCounted(false); // The planes and axes of the origin are not part of the model.
    impl_->renderer->ComputeVisiblePropBounds(box.data());
    impl_->datums->SetCounted(true);
    if (box[0] > box[1]) {
        return std::nullopt;
    }
    return kernel::BoundingBox{{box[0], box[2], box[4]}, {box[1], box[3], box[5]}};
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

void ModelScene::OrbitUpright(double azimuthDegrees, double elevationDegrees) {
    SetCamera(UprightCamera(Camera(), azimuthDegrees, elevationDegrees));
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

void ModelScene::ZoomToWindow(double x0, double y0, double x1, double y1) {
    const double width = std::abs(x1 - x0);
    const double height = std::abs(y1 - y0);
    const int* size = impl_->renderer->GetSize();
    if (width < 1.0 || height < 1.0) {
        return;
    }
    PanByPixels(0.5 * (size[0] - x0 - x1), 0.5 * (size[1] - y0 - y1));
    ZoomAt(0.5 * size[0], 0.5 * size[1], std::min(size[0] / width, size[1] / height));
}

CameraState ModelScene::FittedCamera(const CameraState& state) const {
    vtkCamera* own = impl_->renderer->GetActiveCamera();
    if (!own) {
        return state;
    }
    const CameraState before = Camera();
    ApplyCamera(*own, state);
    impl_->FitCamera();
    const CameraState fitted = Camera();
    ApplyCamera(*own, before);
    impl_->renderer->ResetCameraClippingRange();
    return fitted;
}

bool ModelScene::HasCamera() const noexcept {
    return impl_->hasCamera;
}

vtkActor* ModelScene::BodyActor(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    return it == impl_->bodies.end() ? nullptr : it->second.shadedActor.Get();
}

} // namespace spark3d::viewport
