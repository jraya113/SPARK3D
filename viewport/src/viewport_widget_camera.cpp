// The camera of the 3D view, and its smooth turns.
#include "spark3d/viewport/viewport_widget.hpp"

#include "spark3d/viewport/camera_math.hpp"
#include "viewport_widget_parts.hpp"

#include <vtkCamera.h>

#include <QEasingCurve>
#include <QVariantAnimation>

#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>

namespace spark3d::viewport {

CameraState ViewportWidget::CaptureCameraState() const {
    return impl_->scene->Camera();
}

bool ViewportWidget::HasFramedCamera() const noexcept {
    return impl_->scene->HasCamera();
}

void ViewportWidget::RestoreCameraState(const CameraState& state) {
    StopTurn();
    ShowCamera(state);
}

void ViewportWidget::ShowCamera(const CameraState& state) {
    impl_->scene->SetCamera(state);
    RefreshView();
    emit CameraChanged(state);
}

void ViewportWidget::SetStandardView(StandardView view) {
    FinishTurn();
    RememberView();
    impl_->scene->SetStandardView(view);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::FitAll() {
    FinishTurn();
    RememberView();
    impl_->scene->FitAll();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::OrbitBy(double deltaAzimuthDeg, double deltaElevationDeg) {
    StopTurn();
    impl_->scene->OrbitBy(deltaAzimuthDeg, deltaElevationDeg);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::OrbitUpright(double azimuthDegrees, double elevationDegrees) {
    StopTurn();
    impl_->scene->OrbitUpright(azimuthDegrees, elevationDegrees);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::RollBy(double deltaRollDeg) {
    StopTurn();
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
    StopTurn();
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
    StopTurn();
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

void ViewportWidget::ZoomAt(double x, double y, double factor) {
    StopTurn();
    const double dpr = devicePixelRatioF();
    impl_->scene->ZoomAt(x * dpr, (height() - y) * dpr, factor);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::PanByPixels(double dx, double dy) {
    StopTurn();
    const double dpr = devicePixelRatioF();
    impl_->scene->PanByPixels(dx * dpr, -dy * dpr);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::TurnTo(const CameraState& target, bool animate, std::function<void()> done) {
    FinishTurn();
    RememberView();
    const CameraState now = CaptureCameraState();
    if (!animate || now == target) {
        RestoreCameraState(target);
        if (done) {
            done();
        }
        return;
    }
    // Two projections cannot be mixed, so such a turn is in perspective until it arrives.
    const bool perspective = !now.parallelProjection || !target.parallelProjection;
    impl_->turnFrom = WithPerspective(now, perspective);
    impl_->turnTo = WithPerspective(target, perspective);
    impl_->turnTarget = target;
    impl_->turnDone = std::move(done);
    if (!impl_->turn) {
        impl_->turn = new QVariantAnimation(this);
        impl_->turn->setStartValue(0.0);
        impl_->turn->setEndValue(1.0);
        impl_->turn->setDuration(350);
        impl_->turn->setEasingCurve(QEasingCurve::InOutCubic);
        connect(impl_->turn, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            if (impl_->turning) {
                ShowCamera(CameraBetween(impl_->turnFrom, impl_->turnTo, value.toDouble()));
            }
        });
        connect(impl_->turn, &QVariantAnimation::finished, this, &ViewportWidget::FinishTurn);
    }
    impl_->turning = true;
    impl_->turn->start();
}

bool ViewportWidget::IsTurning() const noexcept {
    return impl_->turning;
}

void ViewportWidget::StopTurn() {
    if (impl_->turning) {
        EndTurn();
    }
}

void ViewportWidget::FinishTurn() {
    if (!impl_->turning) {
        return;
    }
    const auto done = std::exchange(impl_->turnDone, {});
    EndTurn();
    ShowCamera(impl_->turnTarget);
    if (done) {
        done();
    }
}

void ViewportWidget::EndTurn() {
    impl_->turning = false;
    impl_->turn->stop();
    if (const auto done = std::exchange(impl_->turnDone, {})) {
        done();
    }
}

std::optional<kernel::BoundingBox> ViewportWidget::VisibleBox() const {
    return impl_->scene->VisibleBox();
}

std::optional<kernel::Vec3> ViewportWidget::PointInMiddle() const {
    const QPointF middle = ToFramebuffer({0.5 * width(), 0.5 * height()});
    const auto hit = impl_->scene->BodyPointAt(middle.x(), middle.y());
    return hit ? std::optional(hit->second) : std::nullopt;
}

CameraState ViewportWidget::FittedCamera(const CameraState& state) const {
    return impl_->scene->FittedCamera(state);
}

void ViewportWidget::RememberView() {
    constexpr std::size_t kMost = 50;
    const CameraState now = CaptureCameraState();
    if (!impl_->earlierViews.empty() && impl_->earlierViews.back() == now) {
        return;
    }
    impl_->earlierViews.push_back(now);
    if (impl_->earlierViews.size() > kMost) {
        impl_->earlierViews.erase(impl_->earlierViews.begin());
    }
}

void ViewportWidget::PreviousView() {
    FinishTurn();
    if (!impl_->earlierViews.empty()) {
        const CameraState state = impl_->earlierViews.back();
        impl_->earlierViews.pop_back();
        RestoreCameraState(state);
    }
}

} // namespace spark3d::viewport
