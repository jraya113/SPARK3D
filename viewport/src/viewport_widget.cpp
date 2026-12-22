#include "spark3d/viewport/viewport_widget.hpp"

#include "spark3d/viewport/model_scene.hpp"

#include <vtkAxesActor.h>
#include <vtkCamera.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkNew.h>
#include <vtkOrientationMarkerWidget.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkScalarsToColors.h>
#include <vtkSmartPointer.h>

#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPoint>
#include <QShowEvent>
#include <QTimer>

#include <cmath>

namespace spark3d::viewport {

struct ViewportWidget::Impl {
    vtkSmartPointer<vtkGenericOpenGLRenderWindow> renderWindow;
    vtkSmartPointer<vtkRenderer> renderer;
    vtkSmartPointer<vtkScalarBarActor> scalarBar;
    vtkSmartPointer<vtkOrientationMarkerWidget> axesWidget;
    std::unique_ptr<ModelScene> scene;

    QPoint pressPos{};
    bool hasPress = false;

    void BuildScalarBar() {
        scalarBar = vtkSmartPointer<vtkScalarBarActor>::New();
        scalarBar->SetTitle("Simulation");
        scalarBar->SetNumberOfLabels(5);
        scalarBar->SetMaximumWidthInPixels(80);
        scalarBar->VisibilityOff();
        renderer->AddViewProp(scalarBar);
    }
};

ViewportWidget::ViewportWidget(QWidget* parent)
    : QVTKOpenGLNativeWidget(parent),
      impl_(std::make_unique<Impl>()) {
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

    impl_->scene = std::make_unique<ModelScene>(impl_->renderer);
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
    const bool hadCamera = impl_->scene->HasCamera();
    const SceneSyncResult result = impl_->scene->Sync(CaptureBodies(session));
    impl_->scene->SetSketches(CaptureSketches(session));

    // Bodies that were rebuilt lost their simulation colors.
    impl_->scalarBar->SetVisibility(impl_->scene->HasOverlay());

    RefreshView();
    if (hadCamera != impl_->scene->HasCamera()) {
        emit CameraChanged(CaptureCameraState());
    }
    if (result.selectionChanged) {
        emit SelectionChanged(impl_->scene->Selection());
    }
}

SelectionInfo ViewportWidget::PickAtPixel(int x, int y) {
    if (height() <= 0) {
        return SelectionInfo{};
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

    const SelectionInfo result = impl_->scene->Pick(vtkX, vtkY);
    SetSelection(result);
    return result;
}

void ViewportWidget::SetSelection(const SelectionInfo& selection) {
    impl_->scene->SetSelection(selection);
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

void ViewportWidget::ClearSelection() {
    SetSelection(SelectionInfo{});
}

const SelectionInfo& ViewportWidget::CurrentSelection() const noexcept {
    return impl_->scene->Selection();
}

CameraState ViewportWidget::CaptureCameraState() const {
    return impl_->scene->Camera();
}

bool ViewportWidget::HasFramedCamera() const noexcept {
    return impl_->scene->HasCamera();
}

void ViewportWidget::RestoreCameraState(const CameraState& state) {
    impl_->scene->SetCamera(state);
    RefreshView();
    emit CameraChanged(state);
}

void ViewportWidget::SetStandardView(StandardView view) {
    impl_->scene->SetStandardView(view);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::FitAll() {
    impl_->scene->FitAll();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::OrbitBy(double deltaAzimuthDeg, double deltaElevationDeg) {
    impl_->scene->OrbitBy(deltaAzimuthDeg, deltaElevationDeg);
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

void ViewportWidget::ZoomAt(double x, double y, double factor) {
    const double dpr = devicePixelRatioF();
    impl_->scene->ZoomAt(x * dpr, (height() - y) * dpr, factor);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::PanByPixels(double dx, double dy) {
    const double dpr = devicePixelRatioF();
    impl_->scene->PanByPixels(dx * dpr, -dy * dpr);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    impl_->scene->SetHiddenBodies(bodyIds);
    RefreshView();
}

void ViewportWidget::SetStyle(SceneStyle style) {
    impl_->scene->SetStyle(style);
    if (impl_->axesWidget) {
        impl_->axesWidget->SetEnabled(style == SceneStyle::Backdrop ? 1 : 0);
    }
    RefreshView();
}

void ViewportWidget::SetDisplayMode(DisplayMode mode) {
    impl_->scene->SetDisplayMode(mode);
    RefreshView();
}

DisplayMode ViewportWidget::CurrentDisplayMode() const noexcept {
    return impl_->scene->CurrentDisplayMode();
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

void ViewportWidget::ApplyAppearancePreset(const std::string& presetId) {
    if (impl_->scene->ApplyAppearance(presetId)) {
        RefreshView();
    }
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
    const SceneStyle style = impl_->scene->Style();
    impl_->scene->SetStyle(SceneStyle::Backdrop); // The lighting comes with a backdrop of its own.
    ConfigureHdriEnvironment(impl_->renderer, preset);
    impl_->scene->SetStyle(style);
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
