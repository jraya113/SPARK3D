#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/parametric_sketch.hpp"
#endif

#include <QObject>
#include <QString>
#include <QWidget>

class QQuickWidget;

namespace spark3d::ui::tablet {

class QuickVtkViewport;

/// QML-facing bridge exposing selection state, touch/stylus gesture forwarding,
/// and context-sensitive face/edge actions to TabletOverlay.qml.
class TabletBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString selectionKind READ SelectionKindString NOTIFY SelectionUpdated)
    Q_PROPERTY(QString selectionLabel READ SelectionLabel NOTIFY SelectionUpdated)
    Q_PROPERTY(QStringList validCommandLabels READ ValidCommandLabels NOTIFY SelectionUpdated)
    Q_PROPERTY(QString toastMessage READ ToastMessage NOTIFY ToastUpdated)
    Q_PROPERTY(double gizmoPreviewMm READ GizmoPreviewMm NOTIFY GizmoUpdated)
    Q_PROPERTY(QString activeInference READ ActiveInference NOTIFY SketchStateUpdated)
    Q_PROPERTY(QString dofStatus READ DofStatusString NOTIFY SketchStateUpdated)
    Q_PROPERTY(bool constructionMode READ ConstructionMode WRITE SetConstructionMode NOTIFY SketchStateUpdated)

public:
    explicit TabletBridge(document::ICommandSession& session, QObject* parent = nullptr);

    void SetViewport(viewport::ViewportWidget* viewport);
    void UpdateSelection(const viewport::SelectionInfo& sel);
    [[nodiscard]] const viewport::SelectionInfo& Selection() const noexcept { return selection_; }

    [[nodiscard]] QString SelectionKindString() const;
    [[nodiscard]] QString SelectionLabel() const;
    [[nodiscard]] QStringList ValidCommandLabels() const;
    [[nodiscard]] QString ToastMessage() const;
    [[nodiscard]] double GizmoPreviewMm() const noexcept { return gizmoPreviewMm_; }
    [[nodiscard]] QString ActiveInference() const { return activeInference_; }
    [[nodiscard]] QString DofStatusString() const { return dofStatus_; }
    [[nodiscard]] bool ConstructionMode() const { return constructionMode_; }
    void SetConstructionMode(bool enabled);

    Q_INVOKABLE void handleTap(int x, int y);
    Q_INVOKABLE void handleOrbitDrag(double dx, double dy);
    Q_INVOKABLE void handlePinchZoom(double scaleFactor);
    Q_INVOKABLE void pushPullSelected(double offsetMm);
    Q_INVOKABLE void offsetSelectedFace(double offsetMm);
    Q_INVOKABLE void deleteHealSelectedFace();
    Q_INVOKABLE void shellSelectedFace(double thicknessMm);
    /// Adds a "box", "cylinder" or "sphere" next to the existing bodies.
    Q_INVOKABLE void addPrimitive(const QString& kind);
    Q_INVOKABLE void filletSelected(double radiusMm);
    Q_INVOKABLE void chamferSelected(double distanceMm);
    Q_INVOKABLE void sketchOnFace();
    Q_INVOKABLE void projectSelected();
    Q_INVOKABLE void inferSketchSnap(double x1, double y1, double x2, double y2);
    Q_INVOKABLE void applyQuickDimension(double valueMm);
    Q_INVOKABLE void updateGizmoPreview(double deltaMm);
    Q_INVOKABLE void commitGizmoDrag(double deltaMm);
    Q_INVOKABLE void executeCommand(const QString& label);
    Q_INVOKABLE void applyAppearance(const QString& presetId);
    /// Accepts "studio", "warm" or "lab".
    Q_INVOKABLE void applyLighting(const QString& presetId);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void fitAll();
    Q_INVOKABLE void viewIsometric();
    Q_INVOKABLE void requestRemoteCaeInfo();

signals:
    void SelectionUpdated();
    void GizmoUpdated();
    void ToastUpdated();
    void SketchStateUpdated();
    void DocumentMutated();
    void StatusMessage(const QString& message);

private:
    void ShowToast(const QString& msg);

    document::ICommandSession& session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    viewport::SelectionInfo selection_{};
    QString toast_;
    QString activeInference_;
    QString dofStatus_ = QStringLiteral("—");
    bool constructionMode_ = false;
    double gizmoPreviewMm_ = 0.0;
#ifdef SPARK3D_HAS_SKETCH
    sketch::FaceSketch activeSketch_;
#endif
};

/// Which 3D view the tablet workspace shows.
enum class TabletView {
    SharedWidget, // The ViewportWidget it shares with the desktop, under a QML overlay
    QuickItem,    // A QuickVtkViewport inside the QML scene, as on Android
};

[[nodiscard]] constexpr TabletView DefaultTabletView() noexcept {
#if defined(__ANDROID__) || defined(SPARK3D_USE_QUICK_VTK_VIEWPORT)
    return TabletView::QuickItem;
#else
    return TabletView::SharedWidget;
#endif
}

/// Shapr3D-style minimalist Qt Quick workspace hosting the shared full-bleed
/// ViewportWidget underneath a transparent floating QML gesture & action overlay.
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
    /// Brings the workspace's own 3D view up to date. The shared ViewportWidget is synced by
    /// its owner.
    void SyncDocument();
    [[nodiscard]] TabletBridge* Bridge() const noexcept { return bridge_; }
    /// The Qt Quick viewport, or null when the shared ViewportWidget is shown.
    [[nodiscard]] QuickVtkViewport* QuickViewport() const noexcept { return quickViewport_; }

signals:
    void DocumentMutated();
    void StatusMessage(const QString& message);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void ConnectQuickViewport();

    document::ICommandSession& session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    QuickVtkViewport* quickViewport_ = nullptr;
    QQuickWidget* qmlOverlay_ = nullptr;
    TabletBridge* bridge_ = nullptr;
};

} // namespace spark3d::ui::tablet
