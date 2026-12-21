#include "spark3d/ui/tablet/tablet_workspace.hpp"

#if defined(SPARK3D_HAS_QUICK_VTK)
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#include <QQmlEngine>
#endif

#include <QQmlContext>
#include <QQuickWidget>
#include <QResizeEvent>
#include <QUrl>

namespace spark3d::ui::tablet {

TabletBridge::TabletBridge(document::ICommandSession& session, QObject* parent)
    : QObject(parent),
      session_(session) {}

void TabletBridge::SetViewport(viewport::ViewportWidget* viewport) {
    viewport_ = viewport;
    if (viewport_) {
        UpdateSelection(viewport_->CurrentSelection());
    }
}

void TabletBridge::UpdateSelection(const viewport::SelectionInfo& sel) {
    selection_ = sel;
    emit SelectionUpdated();
}

QString TabletBridge::SelectionKindString() const {
    switch (selection_.kind) {
    case viewport::SelectionKind::Face:
        return QStringLiteral("face");
    case viewport::SelectionKind::Edge:
        return QStringLiteral("edge");
    case viewport::SelectionKind::Body:
        return QStringLiteral("body");
    case viewport::SelectionKind::None:
        return QStringLiteral("none");
    }
    return QStringLiteral("none");
}

QString TabletBridge::SelectionLabel() const {
    return QString::fromStdString(selection_.label.empty() ? selection_.bodyId : selection_.label);
}

QString TabletBridge::ToastMessage() const {
    return toast_;
}

void TabletBridge::ShowToast(const QString& msg) {
    toast_ = msg;
    emit ToastUpdated();
    emit StatusMessage(msg);
}

void TabletBridge::handleTap(int x, int y) {
    if (!viewport_) {
        return;
    }
    const auto sel = viewport_->PickAtPixel(x, y);
    UpdateSelection(sel);
}

void TabletBridge::handleOrbitDrag(double dx, double dy) {
    if (!viewport_) {
        return;
    }
    viewport_->OrbitBy(-dx * 0.35, dy * 0.35);
}

void TabletBridge::handlePinchZoom(double scaleFactor) {
    if (!viewport_) {
        return;
    }
    viewport_->ZoomBy(scaleFactor);
}

void TabletBridge::pushPullSelected(double offsetMm) {
    if (selection_.kind != viewport::SelectionKind::Face) {
        ShowToast(tr("Tap a face first."));
        return;
    }
    const auto res = session_.PushPullFace(selection_.bodyId, selection_.subId, offsetMm);
    ShowToast(res.ok ? tr("Face updated (%1 mm)").arg(offsetMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::filletSelected(double radiusMm) {
    if (selection_.kind != viewport::SelectionKind::Edge) {
        ShowToast(tr("Tap an edge first."));
        return;
    }
    const auto res = session_.FilletEdges(selection_.bodyId, {selection_.subId}, radiusMm);
    ShowToast(res.ok ? tr("Fillet applied (%1 mm)").arg(radiusMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::chamferSelected(double distanceMm) {
    if (selection_.kind != viewport::SelectionKind::Edge) {
        ShowToast(tr("Tap an edge first."));
        return;
    }
    const auto res = session_.ChamferEdges(selection_.bodyId, {selection_.subId}, distanceMm);
    ShowToast(res.ok ? tr("Chamfer applied (%1 mm)").arg(distanceMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::clearSelection() {
    if (viewport_) {
        viewport_->ClearSelection();
    }
    UpdateSelection(viewport::SelectionInfo{});
}

void TabletBridge::undo() {
    const auto res = session_.Undo();
    ShowToast(res.ok ? tr("Undo") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::redo() {
    const auto res = session_.Redo();
    ShowToast(res.ok ? tr("Redo") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::fitAll() {
    if (viewport_) {
        viewport_->FitAll();
    }
}

void TabletBridge::viewIsometric() {
    if (viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Isometric);
    }
}

void TabletBridge::requestRemoteCaeInfo() {
    ShowToast(tr("CAE analysis offloads to remote Docker solver worker (/services/cloud)."));
}

TabletWorkspace::TabletWorkspace(document::ICommandSession& session, QWidget* parent)
    : QWidget(parent),
      bridge_(new TabletBridge(session, this)) {
#if defined(SPARK3D_HAS_QUICK_VTK)
    qmlRegisterType<QuickVtkViewport>("Spark3D.Viewport", 1, 0, "SparkQuickVtkViewport");
#endif
    qmlOverlay_ = new QQuickWidget(this);
    qmlOverlay_->setResizeMode(QQuickWidget::SizeRootObjectToView);
#if (defined(__ANDROID__) || defined(SPARK3D_USE_QUICK_VTK_VIEWPORT)) && defined(SPARK3D_HAS_QUICK_VTK)
    qmlOverlay_->setClearColor(Qt::black);
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), bridge_);
    qmlOverlay_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/tablet/qml/TabletAndroidView.qml")));
#else
    qmlOverlay_->setAttribute(Qt::WA_AlwaysStackOnTop);
    qmlOverlay_->setClearColor(Qt::transparent);
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), bridge_);
    qmlOverlay_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/tablet/qml/TabletOverlay.qml")));
#endif

    connect(bridge_, &TabletBridge::DocumentMutated, this, &TabletWorkspace::DocumentMutated);
    connect(bridge_, &TabletBridge::StatusMessage, this, &TabletWorkspace::StatusMessage);
}

void TabletWorkspace::AttachViewport(viewport::ViewportWidget* vp) {
    viewport_ = vp;
    bridge_->SetViewport(viewport_);
    if (!viewport_) {
        return;
    }
    viewport_->setParent(this);
    viewport_->setGeometry(rect());
    viewport_->show();
    qmlOverlay_->setGeometry(rect());
    qmlOverlay_->raise();

    connect(viewport_, &viewport::ViewportWidget::SelectionChanged,
            bridge_, &TabletBridge::UpdateSelection, Qt::UniqueConnection);
}

void TabletWorkspace::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (viewport_) {
        viewport_->setGeometry(rect());
    }
    if (qmlOverlay_) {
        qmlOverlay_->setGeometry(rect());
        qmlOverlay_->raise();
    }
}

} // namespace spark3d::ui::tablet
