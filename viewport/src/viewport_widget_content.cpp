// What the 3D view shows beside the bodies of the document.
#include "spark3d/viewport/viewport_widget.hpp"

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "viewport_widget_parts.hpp"

#include <vtkScalarsToColors.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::viewport {

namespace {

std::optional<kernel::BoundingBox> BoxOf(const ColoredPartList& parts) {
    std::optional<kernel::BoundingBox> box;
    for (const auto& part : parts) {
        for (const auto& point : part->points) {
            const kernel::Vec3 at{point[0], point[1], point[2]};
            if (!box) {
                box = {at, at};
            }
            box->min = {std::min(box->min.x, at.x), std::min(box->min.y, at.y), std::min(box->min.z, at.z)};
            box->max = {std::max(box->max.x, at.x), std::max(box->max.y, at.y), std::max(box->max.z, at.z)};
        }
    }
    return box;
}

} // namespace

void ViewportWidget::ShowAnnotations(const std::vector<drawing::ModelAnnotation>& annotations, int selected) {
    impl_->scene->SetAnnotations(annotations);
    impl_->scene->SelectAnnotation(selected);
    RefreshView();
}

int ViewportWidget::AnnotationAt(double x, double y) {
    UpdatePickRadius();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->PickAnnotation(at.x(), at.y());
}

void ViewportWidget::DragAnnotation(const QPointF& to, bool done) {
    const QPointF at = ToFramebuffer(to);
    const auto place = impl_->scene->OnAnnotationPlane(impl_->annotation, at.x(), at.y());
    if (place && impl_->annotationFrom) {
        const auto& from = *impl_->annotationFrom;
        emit AnnotationDragged(impl_->annotation, {place->x - from.x, place->y - from.y, place->z - from.z}, done);
    }
}

void ViewportWidget::ShowPreview(const document::FeaturePreview& preview) {
    impl_->scene->ShowPreview(preview);
    RefreshView();
    emit PreviewShown(preview);
}

void ViewportWidget::SetFrames(const std::vector<kernel::Plane3>& frames) {
    impl_->scene->SetFrames(frames);
    RefreshView();
}

void ViewportWidget::SetSurroundings(const std::vector<kernel::Shape>& shapes) {
    impl_->scene->SetSurroundings(shapes);
    RefreshView();
}

void ViewportWidget::SetHanging(const std::vector<kernel::Shape>& shapes, const kernel::Plane3& place) {
    const bool isEmpty = !VisibleBox();
    impl_->scene->SetHanging(shapes, place);
    if (isEmpty && !shapes.empty()) {
        FitAll();
    } else {
        RefreshView();
    }
}

void ViewportWidget::MoveHanging(const kernel::Plane3& place) {
    impl_->scene->MoveHanging(place);
    RefreshView();
}

kernel::Vec3 ViewportWidget::PointAtDepthOf(const QPointF& at, const kernel::Vec3& depth) const {
    SizePicture();
    const QPointF pixel = ToFramebuffer(at);
    return impl_->scene->PointAtDepthOf(pixel.x(), pixel.y(), depth);
}

std::optional<QPointF> ViewportWidget::PixelOf(const kernel::Vec3& point) const {
    const auto at = ProjectToScreen(CaptureCameraState(), width(), height(), point);
    return at ? std::optional(QPointF(at->x, at->y)) : std::nullopt;
}

void ViewportWidget::SetBodyShifts(const std::vector<BodyShift>& shifts) {
    impl_->scene->SetBodyShifts(shifts);
    RefreshView();
    emit BodiesShifted(shifts);
}

void ViewportWidget::SetExplodedView(const std::vector<BodyShift>& shifts, bool trails) {
    impl_->exploded = !shifts.empty();
    impl_->scene->SetExplodedView(shifts, trails);
    RefreshView();
    emit ExplodedViewShown(shifts);
}

bool ViewportWidget::ShowsExplodedView() const noexcept {
    return impl_->exploded;
}

void ViewportWidget::GrabBody(double x, double y, const std::vector<std::string>& bodyIds) {
    const QPointF at = ToFramebuffer({x, y});
    impl_->pressedBody = impl_->scene->BodyPointAt(at.x(), at.y());
    if (impl_->pressedBody && std::find(bodyIds.begin(), bodyIds.end(), impl_->pressedBody->first) == bodyIds.end()) {
        impl_->pressedBody.reset();
    }
    if (impl_->pressedBody) {
        emit BodyDragStarted(impl_->pressedBody->first, impl_->pressedBody->second);
    }
}

void ViewportWidget::DragOrOrbit(double x, double y, double azimuthDegrees, double elevationDegrees) {
    if (impl_->pressedBody) {
        DragBody({x, y});
    } else {
        OrbitUpright(azimuthDegrees, elevationDegrees);
    }
}

void ViewportWidget::DropBody() {
    if (impl_->pressedBody) {
        impl_->pressedBody.reset();
        emit BodyDragFinished();
    }
}

void ViewportWidget::ClearPreview() {
    impl_->scene->ClearPreview();
    RefreshView();
    emit PreviewCleared();
}

void ViewportWidget::SetPointClouds(const std::vector<PointCloudGeometry>& clouds) {
    impl_->scene->SetPointClouds(clouds);
    RefreshView();
}

void ViewportWidget::SetColoredParts(const ColoredParts& parts) {
    const bool wasEmpty = !VisibleBox();
    impl_->scene->SetColoredParts(parts);
    const auto list = parts.parts && !parts.parts->empty() ? parts.parts : nullptr;
    if (list != impl_->coloredParts) { // Not for another selection of the same parts
        impl_->coloredParts = list;
        impl_->coloredBox = list ? BoxOf(*list) : std::nullopt;
    }
    emit ColoredPartsShown(parts);
    if (wasEmpty && impl_->coloredParts) {
        FitAll();
    }
    RefreshView();
}

const std::optional<kernel::BoundingBox>& ViewportWidget::ColoredPartsBox() const noexcept {
    return impl_->coloredBox;
}

void ViewportWidget::ClickColoredPart(double x, double y, bool add) {
    if (impl_->coloredParts) {
        emit ColoredPartClicked(ColoredPartAt({x, y}), add);
    }
}

std::string ViewportWidget::ColoredPartAt(const QPointF& at) {
    PrepareToPick();
    const QPointF pixel = ToFramebuffer(at);
    return impl_->scene->ColoredPartAt(pixel.x(), pixel.y());
}

void ViewportWidget::SetGuides(const Guides& guides) {
    impl_->scene->SetGuides(guides);
    RefreshView();
    emit GuidesShown(guides);
}

void ViewportWidget::SetPlaceClicks(bool on) {
    impl_->placeClicks = on;
}

bool ViewportWidget::ClickPlace(double x, double y) {
    if (impl_->placeClicks) {
        emit PlaceClicked(x, y);
    }
    return impl_->placeClicks;
}

std::optional<kernel::Vec3> ViewportWidget::SurfacePoint(double x, double y) {
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    const auto hit = impl_->scene->BodyPointAt(at.x(), at.y());
    return hit ? std::optional(hit->second) : std::nullopt;
}

void ViewportWidget::SetAreas(const std::vector<AreaGeometry>& areas) {
    impl_->scene->SetAreas(areas);
    RefreshView();
}

void ViewportWidget::SetHandles(const std::vector<Handle>& handles) {
    impl_->scene->Handles().Set(impl_->mouseStyle == MouseStyle::Cad ? handles : std::vector<Handle>{});
    RefreshView();
    emit HandlesShown(handles);
}

const std::vector<Handle>& ViewportWidget::Handles() const noexcept {
    return impl_->scene->Handles().Handles();
}

std::optional<QPointF> ViewportWidget::HandlePoint(const std::string& id) const {
    const auto at = impl_->scene->Handles().MiddleOf(id);
    const double dpr = devicePixelRatioF();
    return at ? std::optional(QPointF((*at)[0] / dpr, height() - 1.0 - (*at)[1] / dpr)) : std::nullopt;
}

bool ViewportWidget::IsDraggingHandle() const noexcept {
    return !impl_->scene->Handles().Grabbed().empty();
}

void ViewportWidget::DragHandle(const QPointF& to, bool done) {
    auto& handles = impl_->scene->Handles();
    const std::string id = handles.Grabbed(); // The answer may take the arrow away.
    const QPointF at = ToFramebuffer(to);
    const double value = handles.DragTo(at.x(), at.y());
    const double pixel = handles.PixelSize(id);
    if (done) {
        handles.Release();
    }
    emit HandleDragged(id, value, pixel, done);
    if (done) {
        handles.SetHover({});
        RefreshView();
    }
}

void ViewportWidget::SetOpenSketch(const std::string& id) {
    impl_->scene->SetOpenSketch(id);
    RefreshView();
}

void ViewportWidget::SetGridPlane(const kernel::Plane3& plane) {
    impl_->scene->SetGridPlane(plane);
    RefreshView();
}

void ViewportWidget::SetSection(const std::optional<kernel::Plane3>& plane) {
    impl_->scene->SetSection(plane);
    RefreshView();
    emit SectionShown(Section());
}

const std::optional<kernel::Plane3>& ViewportWidget::Section() const noexcept {
    return impl_->scene->Section();
}

void ViewportWidget::SetSectionView(const std::optional<SectionView>& view) {
    impl_->scene->SetSectionView(view);
    RefreshView();
    emit SectionShown(Section());
}

const std::optional<SectionView>& ViewportWidget::CurrentSectionView() const noexcept {
    return impl_->scene->CurrentSectionView();
}

void ViewportWidget::SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns) {
    impl_->sectionPlane = plane;
    if (!plane) {
        impl_->sectionGrip = SectionGrip::None;
        impl_->wheelRest = 0;
    }
    impl_->scene->SetSectionHandle(plane, turns);
    RefreshView();
}

void ViewportWidget::DragSection(const QPointF& to, bool done) {
    const QPointF from = ToFramebuffer(impl_->pressPos);
    const QPointF at = ToFramebuffer(to);
    const auto by = impl_->scene->SectionDrag(impl_->sectionFrom, impl_->sectionGrip, {from.x(), from.y()}, {at.x(), at.y()});
    if (by) {
        emit SectionDragged(impl_->sectionGrip, *by, done);
    }
}

void ViewportWidget::SetPainting(const std::optional<Painting>& painting) {
    impl_->scene->SetPainting(painting);
    RefreshView();
}

void ViewportWidget::SetStandIn(const std::optional<StandIn>& standIn) {
    impl_->scene->SetStandIn(standIn);
    RefreshView();
    emit StandInShown(standIn);
}

void ViewportWidget::MoveStandIn(
    const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals) {
    impl_->scene->MoveStandIn(points, normals);
    RefreshView();
    emit StandInMoved(points, normals);
}

bool ViewportWidget::HasStandIn() const noexcept {
    return impl_->scene->HasStandIn();
}

bool ViewportWidget::HasPainting() const noexcept {
    return impl_->scene->HasPainting();
}

void ViewportWidget::ShowSimulationOverlay(
    const std::string& bodyId,
    const std::vector<double>& pointScalars) {
    vtkScalarsToColors* colors = impl_->scene->ShowOverlay(bodyId, pointScalars);
    if (!colors) {
        return;
    }
    impl_->scalarBar->SetLookupTable(colors);
    impl_->scalarBar->VisibilityOn();
    RefreshView();
}

void ViewportWidget::ClearSimulationOverlay() {
    impl_->scene->ClearOverlay();
    impl_->scalarBar->VisibilityOff();
    RefreshView();
}

void ViewportWidget::ShowResult(const ResultSurface& surface) {
    const bool shown = impl_->study->ShowResult(surface);
    impl_->scene->SetReplacedBody(shown && !surface.keepBody ? surface.bodyId : std::string());
    RefreshView();
}

void ViewportWidget::MoveResult(const std::vector<kernel::Vec3>& points) {
    impl_->study->MoveResult(points);
    RefreshView();
}

void ViewportWidget::ClearResult() {
    if (HasResult()) {
        impl_->study->ClearResult();
        impl_->scene->SetReplacedBody({});
        RefreshView();
    }
}

bool ViewportWidget::HasResult() const noexcept {
    return impl_->study->HasResult();
}

void ViewportWidget::ShowSymbols(const std::vector<StudySymbol>& symbols, double size) {
    impl_->study->ShowSymbols(symbols, size);
    RefreshView();
}

void ViewportWidget::SetBodyLooks(const std::vector<BodyLook>& looks) {
    impl_->scene->SetBodyLooks(looks);
    if (std::any_of(looks.begin(), looks.end(), [](const auto& look) { return !look.preset.empty() && look.preset != "default"; })) {
        EnsureSurroundings(); // Metal is black without them.
    }
    RefreshView();
    emit BodyLooksChanged(looks);
}

void ViewportWidget::SetCenterMark(const std::optional<kernel::Vec3>& at) {
    impl_->centerMark = at;
    impl_->scene->SetCenterMark(at);
    RefreshView();
    emit CenterMarked(at);
}

const std::optional<kernel::Vec3>& ViewportWidget::CenterMark() const noexcept {
    return impl_->centerMark;
}

void ViewportWidget::ApplyAppearancePreset(const std::string& presetId) {
    if (impl_->scene->ApplyAppearance(presetId)) {
        EnsureSurroundings();
        RefreshView();
    }
}

} // namespace spark3d::viewport
