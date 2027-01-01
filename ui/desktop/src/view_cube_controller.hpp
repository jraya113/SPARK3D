#pragma once

#include "spark3d/ui/desktop/view_settings.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QObject>
#include <QString>

#include <optional>

class QPoint;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class ViewCubeWidget;

/// The middle and the size of what the view was locked to
struct ViewCenter {
    kernel::Vec3 at{};
    double radius = 0.0;
};

/// The view cube, the projection, and turning the view. What belongs to one document is exchanged when another one
/// is shown.
class ViewCubeController final : public QObject {
    Q_OBJECT

public:
    /// Adds the cube to the view. Belongs to the workspace.
    explicit ViewCubeController(DesktopWorkspace& workspace);

    [[nodiscard]] ViewCubeWidget& Cube() const { return *viewCube_; }
    [[nodiscard]] const ViewOptions& Options() const { return viewOptions_; }
    void ChangeViewOptions(const ViewOptions& options);

    /// How the open document is turned, and its home view
    [[nodiscard]] const DocumentView& Document() const { return documentView_; }
    void ChangeDocumentView(const DocumentView& view);
    [[nodiscard]] bool IsModified() const { return documentView_ != savedDocumentView_; }
    void MarkSaved() { savedDocumentView_ = documentView_; }
    void Exchange(DocumentView& view, DocumentView& saved, std::optional<ViewCenter>& lock);

    /// The place that the view turns around until the user clears the lock
    [[nodiscard]] const std::optional<ViewCenter>& Lock() const { return viewLock_; }
    void Unlock() { viewLock_.reset(); }

    /// Shows the cube when it is switched on and there is a model to turn.
    void ShowViewCube();
    void UpdateViewButtons();
    void SetProjection(Projection projection);
    /// This camera, with or without perspective as the user has chosen.
    [[nodiscard]] viewport::CameraState InProjection(const viewport::CameraState& camera) const;
    void OnCameraChanged(const viewport::CameraState& camera);
    /// Turns the view to the side of the model that `direction` points to.
    void LookFrom(const kernel::Vec3& direction);
    void LookFromZone(const viewport::CubeZone& zone) { LookFrom(viewport::DirectionOf(zone, documentView_.frame)); }
    /// Looks squarely at a flat face from outside, without changing the zoom.
    void LookStraightAt(const kernel::Vec3& center, const kernel::Vec3& normal);
    /// Turns the view to the home view of the document.
    void GoHome(bool animate);

private:
    [[nodiscard]] std::optional<ViewCenter> CenterOfSelection() const;
    /// What the view turns around: the locked place, the selection or the middle of the view.
    [[nodiscard]] kernel::Vec3 TurnCenter(const viewport::CameraState& camera) const;
    /// Turns the picture by a quarter.
    void RollView(bool clockwise);
    /// Goes to the closest side, edge or corner of the cube, if it is close enough.
    void SnapView();
    /// Makes the current view the home view. `fits` always shows the whole model from this side.
    void SetHome(bool fits);
    void SetCubeFrame(const viewport::CubeFrame& frame, const QString& message);
    void ShowViewCubeMenu(const QPoint& at);
    void OnViewCubeOptions();

    DesktopWorkspace& workspace_;
    ViewCubeWidget* viewCube_ = nullptr;
    ViewOptions viewOptions_;
    DocumentView documentView_;
    DocumentView savedDocumentView_;
    std::optional<ViewCenter> viewLock_;
    kernel::Vec3 dragCenter_{}; // What a drag of the cube turns the view around
};

} // namespace spark3d::ui::desktop
