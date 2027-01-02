#include "model_scene_impl.hpp"

#include "actor_cut.hpp"
#include "annotation_layer.hpp"
#include "body_groups.hpp"
#include "cloud_layer.hpp"
#include "datum_layer.hpp"
#include "face_actor.hpp"
#include "grid_layer.hpp"
#include "ground_layer.hpp"
#include "handle_layer.hpp"
#include "line_actor.hpp"
#include "line_layer.hpp"
#include "part_layer.hpp"
#include "scene_picker.hpp"
#include "shadow_maps.hpp"
#include "stand_in_layer.hpp"
#include "view_styles.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <vtkCamera.h>
#include <vtkMapper.h>
#include <vtkMath.h>
#include <vtkProperty.h>
#include <vtkSmartPointer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

void ModelScene::Impl::AddLineActors() {
    UseInks();
    sketchLines.actor->GetProperty()->SetLineWidth(2.5);
    trails.actor->GetProperty()->SetColor(0.52, 0.58, 0.64);
    trails.actor->GetProperty()->SetLineWidth(1.5);
    previewLines.actor->GetProperty()->SetLineWidth(3.0);
    helperLines.actor->GetProperty()->SetColor(0.72, 0.43, 0.0);
    helperLines.actor->GetProperty()->SetLineWidth(1.5);
    chosenLines.actor->GetProperty()->SetColor(0.93, 0.45, 0.05);
    chosenLines.actor->GetProperty()->SetLineWidth(5.0);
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

void ModelScene::Impl::UseInks() {
    const bool isPaper = style == SceneStyle::Paper || PartsOf(displayMode).paper;
    SceneInks used = isPaper ? SceneInks{} : inks;
    sketchLines.actor->GetProperty()->SetColor(used.sketch.data());
    previewLines.actor->GetProperty()->SetColor(used.drawing.data());
    guideDots.actor->GetProperty()->SetColor(used.drawing.data());
    datums->SetInks(used);
    annotations->SetInk(used.annotation);
}

void ModelScene::Impl::DrawSketches() {
    std::vector<std::vector<kernel::Vec3>> lines;
    for (const auto& sketch : sketches) {
        if (!hasStandIn && sketch.id != openSketch) {
            lines.insert(lines.end(), sketch.lines.begin(), sketch.lines.end());
        }
    }
    sketchLines.SetLines(lines);
    sketchLines.actor->SetVisibility(lines.empty() || !kinds.sketches ? 0 : 1);
}

void ModelScene::Impl::ShowDatumLayer() {
    datums->SetVisible(datumsVisible);
    datums->SetOriginVisible(style != SceneStyle::Paper); // The grid stands for it.
}

void ModelScene::Impl::UpdateDatumReach() {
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

void ModelScene::Impl::UpdateGrid() {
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

void ModelScene::Impl::UpdateLayers() {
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

void ModelScene::SetExplodedView(const std::vector<BodyShift>& shifts, bool trails) {
    const auto hides = [](const std::vector<BodyShift>& of) { return std::any_of(of.begin(), of.end(), [](const BodyShift& shift) { return shift.hidden; }); };
    const bool changesHidden = hides(shifts) || hides(impl_->exploded);
    impl_->exploded = shifts;
    impl_->showsTrails = trails;
    if (changesHidden) {
        impl_->UpdateHidden();
    }
    impl_->ShowAnnotationKinds();
    SetBodyShifts({});
}

} // namespace spark3d::viewport
