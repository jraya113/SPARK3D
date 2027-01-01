#include "model_scene_impl.hpp"

#include "annotation_layer.hpp"
#include "area_layer.hpp"
#include "body_groups.hpp"
#include "body_looks.hpp"
#include "cloud_layer.hpp"
#include "datum_layer.hpp"
#include "display_shape.hpp"
#include "grid_layer.hpp"
#include "ground_layer.hpp"
#include "handle_layer.hpp"
#include "line_layer.hpp"
#include "near_plane.hpp"
#include "part_layer.hpp"
#include "scene_picker.hpp"
#include "section_handle.hpp"
#include "selection_highlight.hpp"
#include "shadow_maps.hpp"
#include "stand_in_layer.hpp"
#include "view_styles.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <vtkActor.h>
#include <vtkCommand.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkProperty.h>
#include <vtkRenderStepsPass.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkTexture.h>
#include <vtkTranslucentPass.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

namespace {

void ConfigurePolygonOffset() {
    // Prevent Z-fighting globally between shaded B-Rep faces, wireframe edges,
    // pick highlights, and co-located simulation overlays in the same vtkRenderer.
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(-1.5, -1.5);
}

} // namespace

void ModelScene::Impl::BeforeRender() {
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
    impl_->ColorSketches();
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

bool ModelScene::SetObjectVisibility(const ObjectVisibility& kinds) {
    impl_->kinds = kinds;
    impl_->UpdateHidden();
    impl_->layersChanged = true;
    impl_->DrawSketches();
    impl_->datums->SetKinds(kinds);
    impl_->ShowAnnotationKinds();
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
    impl_->ColorSketches();
}

void ModelScene::SetSketchColor(const std::array<double, 3>& color) {
    impl_->sketchColor = color;
    impl_->ColorSketches();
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

vtkActor* ModelScene::BodyActor(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    return it == impl_->bodies.end() ? nullptr : it->second.shadedActor.Get();
}

} // namespace spark3d::viewport
