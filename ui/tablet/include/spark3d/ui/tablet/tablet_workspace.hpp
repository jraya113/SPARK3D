#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QWidget>

class QQuickWidget;

namespace spark3d::ui::tablet {

class FormArrows;

/// Which 3D view the tablet workspace shows.
enum class TabletView {
    SharedWidget, // The ViewportWidget it shares with the desktop, under a QML overlay
    QuickItem,    // A QuickVtkViewport inside the QML scene, as on Android and iPad
};

[[nodiscard]] constexpr TabletView DefaultTabletView() noexcept {
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS) || defined(SPARK3D_USE_QUICK_VTK_VIEWPORT)
    return TabletView::QuickItem;
#else
    return TabletView::SharedWidget;
#endif
}

/// Touch workspace with one 3D view that fills it and a QML interface floating on top.
/// With TabletView::QuickItem the ViewportWidget stays hidden and only carries the selection
/// and camera between the tablet and desktop workspaces.
class TabletWorkspace : public QWidget {
    Q_OBJECT

public:
    /// Falls back to TabletView::SharedWidget when VTK was built without its Qt Quick module.
    explicit TabletWorkspace(
        document::ICommandSession& session,
        QWidget* parent = nullptr,
        TabletView view = DefaultTabletView());

    void AttachViewport(viewport::ViewportWidget* viewport);
    /// Gives the shared viewport back, so that another workspace can show it its own way.
    void ReleaseViewport();
    /// Brings the workspace's own 3D view up to date. The shared ViewportWidget is synced by
    /// its owner.
    void SyncDocument();
    /// Closes what is open over the model: the panel of a command, a menu or a list. Returns false when nothing is.
    bool GoBack();
    [[nodiscard]] TabletBridge* Bridge() const noexcept { return bridge_; }
    /// The Qt Quick viewport, or null when the shared ViewportWidget is shown.
    [[nodiscard]] QuickVtkViewport* QuickViewport() const noexcept { return quickViewport_; }

signals:
    void DocumentMutated();
    void StatusMessage(const QString& message);

protected:
    void resizeEvent(QResizeEvent* event) override;
    /// Watches the panels of commands, which lie over the page.
    void childEvent(QChildEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void ConnectQuickViewport();
    void PlaceViewport();
    /// Moves the Qt Quick viewport along with the shared one.
    void FollowCamera(const viewport::CameraState& camera);

    document::ICommandSession& session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    QuickVtkViewport* quickViewport_ = nullptr;
    QQuickWidget* qmlOverlay_ = nullptr;
    TabletBridge* bridge_ = nullptr;
    FormArrows* formArrows_ = nullptr;
    bool cameraFromQuick_ = false; // The Qt Quick viewport moves the shared one now.
};

} // namespace spark3d::ui::tablet
