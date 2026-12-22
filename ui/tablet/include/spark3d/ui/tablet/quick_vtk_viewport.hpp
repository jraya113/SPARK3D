#pragma once

#include "spark3d/viewport/model_scene.hpp"

#include <QQuickVTKItem.h>

#include <optional>
#include <vector>

namespace spark3d::ui::tablet {

/// Touch-native VTK Qt Quick item used on Android (and optionally desktop tablet mode).
/// Draws the document through the same ModelScene as the desktop ViewportWidget, inside a
/// GLES/OpenGL2 Qt Quick scene graph. VTK turns one-finger drags into orbiting. It does not
/// recognize two-finger gestures from Qt, so QML handlers pass those to zoomAt and panBy.
///
/// Qt Quick may destroy and recreate the VTK side at any time, for example when Android
/// suspends the app. This item therefore keeps what it needs to build the scene again.
class QuickVtkViewport : public QQuickVTKItem {
    Q_OBJECT

public:
    explicit QuickVtkViewport(QQuickItem* parent = nullptr);

    vtkUserData initializeVTK(vtkRenderWindow* renderWindow) override;

    /// Shows the bodies of the document. Call after every document change.
    void SyncDocument(const document::ICommandSession& session);
    void SetSelection(const viewport::SelectionInfo& selection);
    void SetCamera(const viewport::CameraState& camera);

    /// Looks up the edge or face at a point in item coordinates, then emits Picked.
    Q_INVOKABLE void pickAt(double x, double y);
    Q_INVOKABLE void resetIsometricCamera();
    /// Zooms by a factor around a point in item coordinates.
    Q_INVOKABLE void zoomAt(double x, double y, double factor);
    /// Moves the model by a distance in item coordinates.
    Q_INVOKABLE void panBy(double dx, double dy);

signals:
    /// Result of pickAt. Kind None means that empty space was tapped.
    void Picked(const spark3d::viewport::SelectionInfo& selection);
    /// The person orbited, panned or zoomed, or the view was reset.
    void CameraMoved(const spark3d::viewport::CameraState& camera);

protected:
    bool event(QEvent* event) override;
    void touchUngrabEvent() override;

private:
    void ReportCamera(const viewport::ModelScene& scene);

    std::vector<viewport::BodyGeometry> bodies_;
    viewport::SelectionInfo selection_{};
    std::optional<viewport::CameraState> camera_;
};

} // namespace spark3d::ui::tablet
