#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"

#include "spark3d/ui/tablet/touch_sizes.hpp"

#include <vtkCamera.h>
#include <vtkCommand.h>
#include <vtkMath.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

#include <QEvent>
#include <QMetaObject>

#include <algorithm>
#include <array>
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
    /// The model can have grown since the camera was set, and what lies outside the old depth would be cut off.
    void FitDepth() {
        std::array<double, 6> box{};
        renderer->ComputeVisiblePropBounds(box.data());
        if (vtkMath::AreBoundsInitialized(box.data())) {
            renderer->ResetCameraClippingRange(box.data());
            return;
        }
        // Only the grid is there, which does not count, and the old depth can be that of a building.
        vtkCamera* camera = renderer->GetActiveCamera();
        const double distance = std::max(camera->GetDistance(), 1.0e-3);
        camera->SetClippingRange(0.01 * distance, 20.0 * distance);
    }

    vtkSmartPointer<vtkRenderer> renderer;
    std::unique_ptr<viewport::ModelScene> scene;
    std::optional<std::pair<std::string, kernel::Vec3>> grabbed; // The body that follows the finger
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
    setAcceptTouchEvents(false);
    setAcceptedMouseButtons(Qt::NoButton);
    setAcceptHoverEvents(false);
}

QQuickVTKItem::vtkUserData QuickVtkViewport::initializeVTK(vtkRenderWindow* renderWindow) {
    auto state = vtkSmartPointer<QuickVtkState>::New();
    state->renderer = vtkSmartPointer<vtkRenderer>::New();
    viewport::UseDirectBlending(state->renderer);
    renderWindow->AddRenderer(state->renderer);
    state->renderer->AddObserver(vtkCommand::StartEvent, state.Get(), &QuickVtkState::FitDepth); // Before the scene does its own work

    state->scene = std::make_unique<viewport::ModelScene>(state->renderer);
    state->scene->SetFinishLight(lighting_);
    state->scene->SetStyle(viewport::SceneStyle::Paper);
    state->scene->SetDisplayMode(displayMode_);
    state->scene->ApplyAppearance(appearance_);
    state->scene->SetBodyLooks(looks_);
    state->scene->SetCenterMark(centerMark_);
    state->scene->SetHiddenBodies(hidden_);
    state->scene->Sync(bodies_);
    state->scene->SetSketches(sketches_);
    state->scene->SetAnnotations(annotations_);
    state->scene->SetOpenSketch(openSketch_);
    state->scene->SetDatums(datums_);
    state->scene->SetSelectedItems(items_);
    state->scene->SetSection(section_);
    state->scene->SetExplodedView(exploded_);
    if (preview_) {
        state->scene->ShowPreview(*preview_);
    }
    state->scene->SetStandIn(standIn_);
    state->scene->SetColoredParts(parts_);
    state->scene->SetGuides(guides_);
    if (camera_) {
        state->scene->SetCamera(*camera_);
    }
    ReportCamera(*state->scene);
    return state;
}

void QuickVtkViewport::SyncDocument(const document::ICommandSession& session) {
    SyncDocument(session, viewport::CaptureBodies(session));
}

void QuickVtkViewport::SyncDocument(const document::ICommandSession& session, std::vector<viewport::BodyGeometry> bodies) {
    bodies_ = std::move(bodies);
    sketches_ = viewport::CaptureSketches(session);
    annotations_ = viewport::CaptureAnnotations(session);
    datums_ = document::ListDatums(session);
    OnScene([this](viewport::ModelScene& scene) {
        scene.Sync(bodies_);
        scene.SetSketches(sketches_);
        scene.SetAnnotations(annotations_);
        scene.SetDatums(datums_);
    }, true); // The first bodies get framed.
}

void QuickVtkViewport::OnScene(std::function<void(viewport::ModelScene&)> change, bool movesCamera) {
    dispatch_async([this, change = std::move(change), movesCamera](vtkRenderWindow*, vtkUserData userData) {
        if (auto* scene = SceneOf(userData)) {
            const viewport::CameraState before = scene->Camera();
            change(*scene);
            // A camera that stayed is no news. A newer one can wait behind this change, and the old one must not replace it.
            if (movesCamera && scene->Camera() != before) {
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

void QuickVtkViewport::OrbitUpright(double azimuthDegrees, double elevationDegrees) {
    OnScene([=](viewport::ModelScene& scene) { scene.OrbitUpright(azimuthDegrees, elevationDegrees); }, true);
}

void QuickVtkViewport::SetDisplayMode(viewport::DisplayMode mode) {
    displayMode_ = mode;
    OnScene([mode](viewport::ModelScene& scene) { scene.SetDisplayMode(mode); });
}

void QuickVtkViewport::ApplyAppearancePreset(const std::string& presetId) {
    appearance_ = presetId;
    OnScene([presetId](viewport::ModelScene& scene) { scene.ApplyAppearance(presetId); });
}

void QuickVtkViewport::SetBodyLooks(const std::vector<viewport::BodyLook>& looks) {
    looks_ = looks;
    OnScene([looks](viewport::ModelScene& scene) { scene.SetBodyLooks(looks); });
}

void QuickVtkViewport::SetCenterMark(const std::optional<kernel::Vec3>& at) {
    centerMark_ = at;
    OnScene([at](viewport::ModelScene& scene) { scene.SetCenterMark(at); });
}

void QuickVtkViewport::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    hidden_ = bodyIds;
    OnScene([bodyIds](viewport::ModelScene& scene) { scene.SetHiddenBodies(bodyIds); });
}

void QuickVtkViewport::SetLighting(viewport::LightingPreset preset) {
    lighting_ = preset;
    OnScene([preset](viewport::ModelScene& scene) { scene.SetFinishLight(preset); });
}

void QuickVtkViewport::SetSelectedItems(const std::vector<viewport::SelectionInfo>& items) {
    items_ = items;
    OnScene([items](viewport::ModelScene& scene) { scene.SetSelectedItems(items); });
}

void QuickVtkViewport::SelectDatum(const std::string& id) {
    OnScene([id](viewport::ModelScene& scene) { scene.SelectDatum(id); });
}

void QuickVtkViewport::SetOpenSketch(const std::string& id) {
    if (openSketch_ != id) {
        openSketch_ = id;
        OnScene([id](viewport::ModelScene& scene) { scene.SetOpenSketch(id); });
    }
}

void QuickVtkViewport::SetSection(const std::optional<kernel::Plane3>& plane) {
    section_ = plane;
    OnScene([plane](viewport::ModelScene& scene) { scene.SetSection(plane); });
}

void QuickVtkViewport::SetBodyShifts(const std::vector<viewport::BodyShift>& shifts) {
    OnScene([shifts](viewport::ModelScene& scene) { scene.SetBodyShifts(shifts); });
}

void QuickVtkViewport::SetExplodedView(const std::vector<viewport::BodyShift>& shifts) {
    const bool opens = exploded_.empty() && !shifts.empty();
    exploded_ = shifts;
    OnScene([shifts](viewport::ModelScene& scene) { scene.SetExplodedView(shifts); });
    if (opens) {
        FitAll(); // The parts need more room now.
    }
}

void QuickVtkViewport::SetStandIn(const std::optional<viewport::StandIn>& standIn) {
    standIn_ = standIn;
    OnScene([standIn](viewport::ModelScene& scene) { scene.SetStandIn(standIn); });
}

void QuickVtkViewport::MoveStandIn(
    const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals) {
    if (standIn_) {
        standIn_->points = points;
        standIn_->normals = normals;
        OnScene([points, normals](viewport::ModelScene& scene) { scene.MoveStandIn(points, normals); });
    }
}

void QuickVtkViewport::SetColoredParts(const viewport::ColoredParts& parts) {
    parts_ = parts;
    OnScene([parts](viewport::ModelScene& scene) { scene.SetColoredParts(parts); });
}

void QuickVtkViewport::SetGuides(const viewport::Guides& guides) {
    guides_ = guides;
    OnScene([guides](viewport::ModelScene& scene) { scene.SetGuides(guides); });
}

void QuickVtkViewport::ShowPreview(const document::FeaturePreview& preview) {
    preview_ = preview;
    OnScene([preview](viewport::ModelScene& scene) { scene.ShowPreview(preview); });
}

void QuickVtkViewport::ClearPreview() {
    preview_.reset();
    OnScene([](viewport::ModelScene& scene) { scene.ClearPreview(); });
}

void QuickVtkViewport::RestoreCameraState(const viewport::CameraState& camera) {
    camera_ = camera;
    dispatch_async([camera](vtkRenderWindow*, vtkUserData userData) {
        if (auto* scene = SceneOf(userData)) {
            scene->SetCamera(camera);
        }
    });
}

void QuickVtkViewport::PickAt(double x, double y, viewport::SelectionFilter filter, bool twice) {
    dispatch_async([this, x, y, filter, twice, radius = pickRadius_](vtkRenderWindow* renderWindow, vtkUserData userData) {
        auto* scene = SceneOf(userData);
        if (!scene || width() <= 0.0 || height() <= 0.0) {
            return;
        }
        // Item coordinates start at the top left, VTK framebuffer pixels at the bottom left.
        const int* size = renderWindow->GetSize();
        const double vtkX = x * size[0] / width();
        const double vtkY = (height() - y) * size[1] / height() - 1.0;
        scene->SetPickRadius(radius * size[1] / height());
        const viewport::SelectionInfo picked = scene->Pick(vtkX, vtkY, filter);
        const std::string datum = twice ? std::string() : scene->PickDatum(vtkX, vtkY, picked);
        QMetaObject::invokeMethod(
            this, [=, this]() {
                if (datum.empty()) {
                    emit Picked(picked, x, y, twice);
                } else {
                    emit DatumPicked(datum, picked, x, y);
                }
            }, Qt::QueuedConnection);
    });
}

void QuickVtkViewport::ZoomAt(double x, double y, double factor) {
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

void QuickVtkViewport::PanByPixels(double dx, double dy) {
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

void QuickVtkViewport::GrabBody(double x, double y, const std::vector<std::string>& bodyIds) {
    dispatch_async([this, x, y, bodyIds](vtkRenderWindow* renderWindow, vtkUserData userData) {
        auto* state = static_cast<QuickVtkState*>(userData.Get());
        if (!state || !state->scene || width() <= 0.0 || height() <= 0.0) {
            return;
        }
        const int* size = renderWindow->GetSize();
        state->grabbed = state->scene->BodyPointAt(x * size[0] / width(), (height() - y) * size[1] / height() - 1.0);
        if (state->grabbed && std::find(bodyIds.begin(), bodyIds.end(), state->grabbed->first) == bodyIds.end()) {
            state->grabbed.reset();
        }
        if (state->grabbed) {
            QMetaObject::invokeMethod(
                this, [this, body = *state->grabbed]() { emit BodyDragStarted(body.first, body.second); },
                Qt::QueuedConnection);
        }
    });
}

void QuickVtkViewport::DragOrOrbit(double x, double y, double azimuthDegrees, double elevationDegrees) {
    dispatch_async([=, this](vtkRenderWindow* renderWindow, vtkUserData userData) {
        auto* state = static_cast<QuickVtkState*>(userData.Get());
        if (!state || !state->scene || width() <= 0.0 || height() <= 0.0) {
            return;
        }
        if (!state->grabbed) {
            state->scene->OrbitUpright(azimuthDegrees, elevationDegrees);
            ReportCamera(*state->scene);
            return;
        }
        const int* size = renderWindow->GetSize();
        const kernel::Vec3 to = state->scene->PointAtDepthOf(
            x * size[0] / width(), (height() - y) * size[1] / height() - 1.0, state->grabbed->second);
        QMetaObject::invokeMethod(this, [this, to]() { emit BodyDragged(to); }, Qt::QueuedConnection);
    });
}

void QuickVtkViewport::DropBody() {
    dispatch_async([this](vtkRenderWindow*, vtkUserData userData) {
        auto* state = static_cast<QuickVtkState*>(userData.Get());
        if (state && std::exchange(state->grabbed, std::nullopt)) {
            QMetaObject::invokeMethod(this, [this]() { emit BodyDragFinished(); }, Qt::QueuedConnection);
        }
    });
}

bool QuickVtkViewport::event(QEvent* event) {
    // QQuickVTKItem hands every event to VTK, which would drop these two instead of running them.
    if (event->type() == QEvent::MetaCall || event->type() == QEvent::DeferredDelete) {
        return QQuickItem::event(event);
    }
    return QQuickVTKItem::event(event);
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
