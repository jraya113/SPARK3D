#include "spark3d/viewport/viewport_widget.hpp"

#include "spark3d/viewport/model_scene.hpp"
#include "viewport_widget_parts.hpp"

#include <vtkAxesActor.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkNew.h>
#include <vtkOrientationMarkerWidget.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkSmartPointer.h>

#include <QOpenGLContext>
#include <QPoint>
#include <QRubberBand>
#include <QShowEvent>
#include <QTimer>
#include <QVariantAnimation>

#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::viewport {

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
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    UseDirectBlending(impl_->renderer);
#endif
    impl_->renderWindow->AddRenderer(impl_->renderer);

    if (impl_->renderWindow->GetInteractor()) {
        impl_->renderWindow->GetInteractor()->SetInteractorStyle(impl_->orbitStyle);
    }

    impl_->scene = std::make_unique<ModelScene>(impl_->renderer);
    impl_->study = std::make_unique<StudyScene>(impl_->renderer);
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

    impl_->hoverTimer = new QTimer(this);
    impl_->hoverTimer->setSingleShot(true);
    impl_->hoverTimer->setInterval(20); // Picking on every mouse event would lag on large models.
    connect(impl_->hoverTimer, &QTimer::timeout, this, [this]() {
        if (impl_->preselected) {
            return;
        }
        UpdatePickRadius();
        const QPointF at = ToFramebuffer(impl_->hoverPos);
        if (impl_->sectionPlane) {
            const SectionGrip grip = impl_->scene->PickSectionHandle(at.x(), at.y());
            if (impl_->scene->SetSectionHandleHover(grip)) {
                RefreshView();
            }
            if (grip != SectionGrip::None) {
                return;
            }
        }
        const std::string handle = impl_->scene->Handles().Pick(at.x(), at.y());
        const bool arrow = impl_->scene->Handles().SetHover(handle);
        const SelectionInfo item = handle.empty() ? impl_->scene->Pick(at.x(), at.y()) : SelectionInfo{};
        const std::string datum = (impl_->annotationsPickable || impl_->datumsPickable) && handle.empty() ? impl_->scene->PickDatum(at.x(), at.y(), item) : std::string();
        const bool other = impl_->scene->SetDatumHover(datum);
        if (impl_->scene->SetHover(datum.empty() ? item : SelectionInfo{}) || other || arrow) {
            RefreshView();
        }
    });

    setMinimumSize(320, 240);
    setFocusPolicy(Qt::StrongFocus);
}

ViewportWidget::~ViewportWidget() = default;

void ViewportWidget::SyncDocument(const document::ICommandSession& session) {
    const bool hadCamera = impl_->scene->HasCamera();
    const SceneSyncResult result = impl_->scene->Sync(CaptureBodies(session));
    const bool lostSketch = impl_->scene->SetSketches(CaptureSketches(session));
    impl_->scene->SetAnnotations(CaptureAnnotations(session));
    impl_->scene->SetDatums(document::ListDatums(session));

    // Bodies that were rebuilt lost their simulation colors.
    impl_->scalarBar->SetVisibility(impl_->scene->HasOverlay());

    RefreshView();
    if (hadCamera != impl_->scene->HasCamera()) {
        emit CameraChanged(CaptureCameraState());
    }
    if (result.selectionChanged || lostSketch) {
        emit SelectionChanged(impl_->scene->Selection());
    }
}

void ViewportWidget::SizePicture() const {
    // VTK uses bottom-left pixel origin in framebuffer pixels (handle HiDPI scaling).
    const double dpr = devicePixelRatioF();
    const int fbW = static_cast<int>(std::lround(width() * dpr));
    const int fbH = static_cast<int>(std::lround(height() * dpr));
    if (!impl_->renderWindow) {
        return;
    }
    const int* size = impl_->renderWindow->GetSize();
    // While nothing is drawn here, Qt does not tell the picture about a new size: on Android, where another view draws the
    // model, and on a computer without OpenGL.
    const bool isDrawn = isVisible() && context() && context()->isValid();
    const bool isOld = !isDrawn && (size[0] != fbW || size[1] != fbH);
    if (size[0] == 0 || size[1] == 0 || isOld) {
        impl_->renderWindow->SetSize(fbW, fbH);
    }
}

void ViewportWidget::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    impl_->scene->SetHiddenBodies(bodyIds);
    RefreshView();
}

std::vector<std::string> ViewportWidget::HiddenBodies() const {
    return impl_->scene->HiddenBodies();
}

void ViewportWidget::SetStyle(SceneStyle style) {
    impl_->scene->SetStyle(style);
    if (impl_->axesWidget) {
        impl_->axesWidget->SetEnabled(style == SceneStyle::Backdrop ? 1 : 0);
    }
    RefreshView();
}

void ViewportWidget::SetObjectVisibility(const ObjectVisibility& kinds) {
    const bool lostSketch = impl_->scene->SetObjectVisibility(kinds);
    RefreshView();
    if (lostSketch) {
        emit SelectionChanged(impl_->scene->Selection());
    }
}

const ObjectVisibility& ViewportWidget::CurrentObjectVisibility() const noexcept {
    return impl_->scene->CurrentObjectVisibility();
}

void ViewportWidget::SetGroundAndShadows(const GroundAndShadows& wanted) {
    impl_->scene->SetGroundAndShadows(wanted);
    RefreshView();
}

const GroundAndShadows& ViewportWidget::CurrentGroundAndShadows() const noexcept {
    return impl_->scene->CurrentGroundAndShadows();
}

void ViewportWidget::SetDisplayMode(DisplayMode mode) {
    if (mode == DisplayMode::Realistic) {
        EnsureSurroundings();
    }
    impl_->scene->SetDisplayMode(mode);
    RefreshView();
}

DisplayMode ViewportWidget::CurrentDisplayMode() const noexcept {
    return impl_->scene->CurrentDisplayMode();
}

QImage ViewportWidget::Picture() {
    const bool axes = impl_->axesWidget && impl_->axesWidget->GetEnabled() != 0;
    if (axes) {
        impl_->axesWidget->SetEnabled(0);
    }
    RefreshView();
    RenderNow();
    QImage picture = grabFramebuffer();
    if (axes) {
        impl_->axesWidget->SetEnabled(1);
    }
    RefreshView();
    return picture;
}

void ViewportWidget::EnsureSurroundings() {
    if (impl_->renderer->GetEnvironmentTexture()) {
        return;
    }
    std::array<double, 3> bottom{};
    std::array<double, 3> top{};
    impl_->renderer->GetBackground(bottom.data());
    impl_->renderer->GetBackground2(top.data());
    const bool gradient = impl_->renderer->GetGradientBackground();
    ConfigureHdriEnvironment(impl_->renderer, LightingPreset::StudioNeutral);
    impl_->renderer->SetBackground(bottom.data());
    impl_->renderer->SetBackground2(top.data());
    impl_->renderer->SetGradientBackground(gradient);
}

void ViewportWidget::RefreshView() {
    if (impl_->renderer) {
        impl_->renderer->ResetCameraClippingRange();
        impl_->scene->Handles().Place(devicePixelRatioF());
    }
    if (!impl_->waitsForPicture) {
        impl_->waitsForPicture = true;
        // Nothing reaches the screen before the command ends, so all its changes need only one picture.
        QMetaObject::invokeMethod(this, &ViewportWidget::RenderNow, Qt::QueuedConnection);
    }
}

void ViewportWidget::RenderNow() {
    if (!impl_->waitsForPicture) {
        return;
    }
    impl_->waitsForPicture = false;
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

QPointF ViewportWidget::ToFramebuffer(const QPointF& at) const {
    const double dpr = devicePixelRatioF();
    return {at.x() * dpr, (height() - at.y() - 1.0) * dpr};
}

void ViewportWidget::SetBackground(const QColor& top, const QColor& bottom) {
    impl_->renderer->SetBackground(bottom.redF(), bottom.greenF(), bottom.blueF());
    impl_->renderer->SetBackground2(top.redF(), top.greenF(), top.blueF());
    const double text = 0.5 * (top.lightnessF() + bottom.lightnessF()) > 0.5 ? 0.1 : 0.95;
    impl_->study->SetTextColor(text, text, text);
    RefreshView();
}

void ViewportWidget::SetInks(const SceneInks& inks) {
    impl_->scene->SetInks(inks);
    if (auto* axes = impl_->axesWidget ? vtkAxesActor::SafeDownCast(impl_->axesWidget->GetOrientationMarker()) : nullptr) {
        for (vtkProperty* part : {axes->GetZAxisShaftProperty(), axes->GetZAxisTipProperty()}) {
            part->SetColor(inks.cornerZ[0], inks.cornerZ[1], inks.cornerZ[2]);
        }
    }
    RefreshView();
}

} // namespace spark3d::viewport
