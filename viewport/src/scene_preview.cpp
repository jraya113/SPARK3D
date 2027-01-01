#include "model_scene_impl.hpp"

#include "actor_cut.hpp"
#include "body_cut.hpp"
#include "body_looks.hpp"
#include "datum_layer.hpp"
#include "display_shape.hpp"
#include "line_actor.hpp"
#include "painting_actor.hpp"
#include "scene_marks.hpp"
#include "stand_in_layer.hpp"
#include "view_styles.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <TopoDS_Shape.hxx>

#include <vtkActor.h>
#include <vtkActor2D.h>
#include <vtkBoundingBox.h>
#include <vtkMapper.h>
#include <vtkMatrix4x4.h>
#include <vtkProperty.h>
#include <vtkRenderWindow.h>
#include <vtkSmartPointer.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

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

void ModelScene::Impl::DrawFrames(vtkSmartPointer<vtkActor>& actor, const std::vector<kernel::Plane3>& places) {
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

void ModelScene::Impl::ClearPreview() {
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

void ModelScene::Impl::MakeGhost(const std::string& id) {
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

void ModelScene::ShowPreview(const document::FeaturePreview& preview) {
    using kernel::BooleanOp;
    const auto lastLooks = impl_->sharedLooks.StartPreview(); // Until this one has taken what it needs of them
    impl_->ClearPreview();
    const auto add = [this](const kernel::Shape& source, const std::string& id) -> BodyRenderEntry* {
        const auto shared = impl_->sharedLooks.Of({id, source, {}, {}, {}});
        const TopoDS_Shape shape = shared ? MovedShape(*shared, source) : CopyForDisplay(source);
        if (shape.IsNull()) {
            return nullptr;
        }
        if (shared) {
            impl_->sharedLooks.KeepForNext(shared);
        }
        auto entry = impl_->BuildEntry({id, source, {}, {}, {}}, shape, shared);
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

} // namespace spark3d::viewport
