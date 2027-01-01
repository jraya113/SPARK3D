#include "model_scene_impl.hpp"

#include "datum_layer.hpp"
#include "scene_picker.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <vtkCamera.h>
#include <vtkMath.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::viewport {

namespace {

void ApplyCamera(vtkCamera& camera, const CameraState& state) {
    camera.SetPosition(state.position.data());
    camera.SetFocalPoint(state.focalPoint.data());
    camera.SetViewUp(state.viewUp.data());
    camera.SetParallelScale(state.parallelScale);
    camera.SetViewAngle(state.viewAngle);
    camera.SetParallelProjection(state.parallelProjection ? 1 : 0);
}

/// How far in front of the camera the nearest body in a window of the view is. Looks at a few places only.
std::optional<double> NearestDepth(const ModelScene& scene, vtkCamera& camera, const std::array<double, 2>& from, const std::array<double, 2>& to) {
    constexpr int kPlaces = 7; // In each direction
    std::array<double, 3> eye{};
    std::array<double, 3> way{};
    camera.GetPosition(eye.data());
    camera.GetDirectionOfProjection(way.data());
    std::optional<double> nearest;
    for (int i = 0; i < kPlaces * kPlaces; ++i) {
        const double right = (i % kPlaces + 0.5) / kPlaces;
        const double up = (i / kPlaces + 0.5) / kPlaces;
        const auto hit = scene.BodyPointAt(from[0] + right * (to[0] - from[0]), from[1] + up * (to[1] - from[1]));
        if (!hit) {
            continue;
        }
        const auto& [x, y, z] = hit->second;
        const double depth = (x - eye[0]) * way[0] + (y - eye[1]) * way[1] + (z - eye[2]) * way[2];
        if (depth > 0.0 && (!nearest || depth < *nearest)) {
            nearest = depth;
        }
    }
    return nearest;
}

} // namespace

void ModelScene::Impl::FitCamera() {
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

std::optional<std::array<double, 6>> ModelScene::Impl::ModelBox() const {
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
    if (vtkCamera* cam = impl_->renderer->GetActiveCamera(); cam && !cam->GetParallelProjection()) {
        // The camera moves towards its focal point, and would pass a part that lies in front of it.
        if (const auto depth = NearestDepth(*this, *cam, {x0, y0}, {x1, y1})) {
            cam->SetDistance(*depth);
        }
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

} // namespace spark3d::viewport
