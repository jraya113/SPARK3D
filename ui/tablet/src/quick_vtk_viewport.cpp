#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"

#include <vtkCommand.h>
#include <vtkInteractorStyleMultiTouchCamera.h>
#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

#include <QEvent>
#include <QMetaObject>

#include <memory>
#include <utility>

namespace spark3d::ui::tablet {

namespace {

struct QuickVtkState : public vtkObject {
    static QuickVtkState* New() {
        auto* obj = new QuickVtkState;
        obj->InitializeObjectBase();
        return obj;
    }
    vtkSmartPointer<vtkRenderer> renderer;
    std::unique_ptr<viewport::ModelScene> scene;
};

viewport::ModelScene* SceneOf(const QQuickVTKItem::vtkUserData& userData) {
    auto* state = static_cast<QuickVtkState*>(userData.Get());
    return state ? state->scene.get() : nullptr;
}

} // namespace

// Qt blocks the GUI thread while initializeVTK and dispatch_async functions run, so they may
// read this item's members. Results go back to the GUI thread through queued calls.

QuickVtkViewport::QuickVtkViewport(QQuickItem* parent)
    : QQuickVTKItem(parent) {
    setAcceptTouchEvents(true);
    setAcceptedMouseButtons(Qt::AllButtons);
    // Nothing here reacts to hovering, and each hover event would cost a redraw.
    setAcceptHoverEvents(false);
}

QQuickVTKItem::vtkUserData QuickVtkViewport::initializeVTK(vtkRenderWindow* renderWindow) {
    auto state = vtkSmartPointer<QuickVtkState>::New();
    state->renderer = vtkSmartPointer<vtkRenderer>::New();
    renderWindow->AddRenderer(state->renderer);

    if (vtkRenderWindowInteractor* iren = renderWindow->GetInteractor()) {
        vtkNew<vtkInteractorStyleMultiTouchCamera> multiTouch;
        iren->SetInteractorStyle(multiTouch);
    }

    state->scene = std::make_unique<viewport::ModelScene>(state->renderer);
    if (lighting_) {
        viewport::ConfigureHdriEnvironment(state->renderer, *lighting_);
    }
    state->scene->SetStyle(viewport::SceneStyle::Paper);
    state->scene->SetDisplayMode(displayMode_);
    state->scene->ApplyAppearance(appearance_);
    state->scene->SetHiddenBodies(hidden_);
    state->scene->Sync(bodies_);
    state->scene->SetSketches(sketches_);
    state->scene->SetSelection(selection_);
    if (camera_) {
        state->scene->SetCamera(*camera_);
    }
    ReportCamera(*state->scene);
    return state;
}

void QuickVtkViewport::SyncDocument(const document::ICommandSession& session) {
    bodies_ = viewport::CaptureBodies(session);
    sketches_ = viewport::CaptureSketches(session);
    OnScene([this](viewport::ModelScene& scene) {
        scene.Sync(bodies_);
        scene.SetSketches(sketches_);
    }, true); // The first bodies get framed.
}

void QuickVtkViewport::OnScene(std::function<void(viewport::ModelScene&)> change, bool movesCamera) {
    dispatch_async([this, change = std::move(change), movesCamera](vtkRenderWindow*, vtkUserData userData) {
        if (auto* scene = SceneOf(userData)) {
            change(*scene);
            if (movesCamera) {
                ReportCamera(*scene);
            }
        }
    });
}

void QuickVtkViewport::SetStandardView(viewport::StandardView view) {
    OnScene([view](viewport::ModelScene& scene) { scene.SetStandardView(view); }, true);
}

void QuickVtkViewport::FitAll() {
    OnScene([](viewport::ModelScene& scene) { scene.FitAll(); }, true);
}

void QuickVtkViewport::OrbitBy(double azimuthDegrees, double elevationDegrees) {
    OnScene([=](viewport::ModelScene& scene) { scene.OrbitBy(azimuthDegrees, elevationDegrees); }, true);
}

void QuickVtkViewport::SetDisplayMode(viewport::DisplayMode mode) {
    displayMode_ = mode;
    OnScene([mode](viewport::ModelScene& scene) { scene.SetDisplayMode(mode); });
}

void QuickVtkViewport::ApplyAppearancePreset(const std::string& presetId) {
    appearance_ = presetId;
    OnScene([presetId](viewport::ModelScene& scene) { scene.ApplyAppearance(presetId); });
}

void QuickVtkViewport::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    hidden_ = bodyIds;
    OnScene([bodyIds](viewport::ModelScene& scene) { scene.SetHiddenBodies(bodyIds); });
}

void QuickVtkViewport::SetLighting(viewport::LightingPreset preset) {
    lighting_ = preset;
    dispatch_async([preset](vtkRenderWindow*, vtkUserData userData) {
        auto* state = static_cast<QuickVtkState*>(userData.Get());
        if (state && state->scene) {
            state->scene->SetStyle(viewport::SceneStyle::Backdrop);
            viewport::ConfigureHdriEnvironment(state->renderer, preset);
            state->scene->SetStyle(viewport::SceneStyle::Paper);
        }
    });
}

void QuickVtkViewport::SetSelection(const viewport::SelectionInfo& selection) {
    selection_ = selection;
    dispatch_async([this](vtkRenderWindow*, vtkUserData userData) {
        if (auto* scene = SceneOf(userData)) {
            scene->SetSelection(selection_);
        }
    });
}

void QuickVtkViewport::SetCamera(const viewport::CameraState& camera) {
    camera_ = camera;
    dispatch_async([camera](vtkRenderWindow*, vtkUserData userData) {
        if (auto* scene = SceneOf(userData)) {
            scene->SetCamera(camera);
        }
    });
}

void QuickVtkViewport::pickAt(double x, double y) {
    dispatch_async([this, x, y](vtkRenderWindow* renderWindow, vtkUserData userData) {
        auto* scene = SceneOf(userData);
        if (!scene || width() <= 0.0 || height() <= 0.0) {
            return;
        }
        // Item coordinates start at the top left, VTK framebuffer pixels at the bottom left.
        const int* size = renderWindow->GetSize();
        const double vtkX = x * size[0] / width();
        const double vtkY = (height() - y) * size[1] / height() - 1.0;
        const viewport::SelectionInfo picked = scene->Pick(vtkX, vtkY);
        QMetaObject::invokeMethod(this, [this, picked]() { emit Picked(picked); }, Qt::QueuedConnection);
    });
}

void QuickVtkViewport::zoomAt(double x, double y, double factor) {
    dispatch_async([this, x, y, factor](vtkRenderWindow* renderWindow, vtkUserData userData) {
        auto* scene = SceneOf(userData);
        if (!scene || width() <= 0.0 || height() <= 0.0) {
            return;
        }
        const int* size = renderWindow->GetSize();
        scene->ZoomAt(x * size[0] / width(), (height() - y) * size[1] / height(), factor);
        ReportCamera(*scene);
    });
}

void QuickVtkViewport::panBy(double dx, double dy) {
    dispatch_async([this, dx, dy](vtkRenderWindow* renderWindow, vtkUserData userData) {
        auto* scene = SceneOf(userData);
        if (!scene || height() <= 0.0) {
            return;
        }
        const double pixelRatio = renderWindow->GetSize()[1] / height();
        scene->PanByPixels(dx * pixelRatio, -dy * pixelRatio);
        ReportCamera(*scene);
    });
}

void QuickVtkViewport::touchUngrabEvent() {
    QQuickVTKItem::touchUngrabEvent();
    // A QML handler took the fingers over, so VTK never sees them lift: end its orbit here.
    dispatch_async([](vtkRenderWindow* renderWindow, vtkUserData) {
        if (vtkRenderWindowInteractor* iren = renderWindow->GetInteractor()) {
            iren->InvokeEvent(vtkCommand::LeftButtonReleaseEvent, nullptr);
        }
    });
}

bool QuickVtkViewport::event(QEvent* event) {
    // QQuickVTKItem hands every event to VTK, which would drop these two instead of running them.
    if (event->type() == QEvent::MetaCall || event->type() == QEvent::DeferredDelete) {
        return QQuickItem::event(event);
    }
    const bool handled = QQuickVTKItem::event(event);
    switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
    case QEvent::Wheel:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
        // Runs right after the base class has passed the event to VTK.
        dispatch_async([this](vtkRenderWindow*, vtkUserData userData) {
            if (const auto* scene = SceneOf(userData)) {
                ReportCamera(*scene);
            }
        });
        break;
    default:
        break;
    }
    return handled;
}

void QuickVtkViewport::ReportCamera(const viewport::ModelScene& scene) {
    const viewport::CameraState camera = scene.Camera();
    if (!scene.HasCamera() || camera_ == camera) {
        return;
    }
    camera_ = camera;
    QMetaObject::invokeMethod(this, [this, camera]() { emit CameraMoved(camera); }, Qt::QueuedConnection);
}

} // namespace spark3d::ui::tablet
