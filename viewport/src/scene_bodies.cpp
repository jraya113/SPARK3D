#include "model_scene_impl.hpp"

#include "annotation_layer.hpp"
#include "bead_look.hpp"
#include "body_cut.hpp"
#include "body_looks.hpp"
#include "display_shape.hpp"
#include "face_actor.hpp"
#include "line_actor.hpp"
#include "scene_picker.hpp"
#include "shared_looks.hpp"
#include "thread_look.hpp"
#include "view_styles.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/viewport/model_scene.hpp"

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
#include <vtkMapper.h>
#include <vtkMatrix4x4.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkSmartPointer.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spark3d::viewport {

void ModelScene::Impl::CutBody(BodyRenderEntry& entry) {
    viewport::CutBody(entry, renderer, section.AsCut(), displayMode);
    layersChanged = true;
}

void ModelScene::Impl::RemoveActors(BodyRenderEntry& entry) {
    picker->Forget(entry);
    renderer->RemoveActor(entry.shadedActor);
    renderer->RemoveActor(entry.edgeActor);
    for (const auto& actor : entry.decalActors) {
        renderer->RemoveActor(actor);
    }
    RemoveCut(entry, renderer);
}

void ModelScene::Impl::DrawRipples(BodyRenderEntry& entry) {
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

void ModelScene::Impl::DrawThreads(BodyRenderEntry& entry) const {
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

BodyRenderEntry ModelScene::Impl::BuildEntry(const BodyGeometry& body, const TopoDS_Shape& occt, const std::shared_ptr<const SharedLook>& shared) {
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

void ModelScene::Impl::ApplyDisplayMode(const std::string& bodyId, BodyRenderEntry& entry) {
    ApplyVisibility(bodyId, entry);
    looks->ShowDecals(bodyId, entry);
}

void ModelScene::Impl::ApplyVisibility(const std::string& bodyId, BodyRenderEntry& entry) {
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

void ModelScene::Impl::UpdateHidden() {
    hidden = askedToHide;
    for (const auto& shift : exploded) {
        if (shift.hidden) {
            hidden.insert(shift.bodyId);
        }
    }
    for (const auto& [id, entry] : bodies) {
        if (entry.isSurface && !kinds.surfaces) {
            hidden.insert(id);
        }
    }
    for (auto& [id, entry] : bodies) {
        ApplyDisplayMode(id, entry);
    }
}

void ModelScene::Impl::ShowAnnotationKinds() {
    const bool isExploded = std::any_of(exploded.begin(), exploded.end(), [](const BodyShift& shift) { return shift.exploded; });
    annotations->SetShown(kinds.annotations, kinds.welds && !isExploded);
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

void ModelScene::SetBodyLooks(const std::vector<BodyLook>& looks) {
    impl_->looks->Set(looks);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->looks->Apply(id, entry);
    }
    for (const auto& id : std::vector<std::string>(impl_->ghosts)) {
        impl_->MakeGhost(id); // It lost its see-through look.
    }
}

} // namespace spark3d::viewport
