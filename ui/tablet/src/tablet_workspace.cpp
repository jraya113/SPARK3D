#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include "form_arrows.hpp"
#include "spark3d/ui/shell/program_setup.hpp"
#include "spark3d/ui/tablet/icon_provider.hpp"
#include "spark3d/ui/tablet/page_view.hpp"

#if defined(SPARK3D_HAS_QUICK_VTK)
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#endif

#include <QChildEvent>
#include <QDialog>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWidget>
#include <QResizeEvent>
#include <QUrl>
#include <QVariant>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitTabletResources() {
    Q_INIT_RESOURCE(tablet_resources);
}

namespace spark3d::ui::tablet {

TabletWorkspace::TabletWorkspace(document::ICommandSession& session, QWidget* parent, TabletView view)
    : QWidget(parent),
      session_(session) {
    InitTabletResources();
    qmlRegisterType<PageView>("Spark3D.Tablet", 1, 0, "SparkPageView");
#if defined(SPARK3D_HAS_QUICK_VTK)
    qmlRegisterType<QuickVtkViewport>("Spark3D.Viewport", 1, 0, "SparkQuickVtkViewport");
#else
    view = TabletView::SharedWidget;
#endif
    // The bridge belongs to the QML widget, which deletes its bindings before its children. As a
    // sibling it could go first, and every binding would then report an error on exit.
    qmlOverlay_ = new QQuickWidget(this);
    AddIconProvider(*qmlOverlay_->engine());
    bridge_ = new TabletBridge(session, qmlOverlay_);
    AddMaterialPictures(*qmlOverlay_->engine(), *bridge_);
    qmlOverlay_->setResizeMode(QQuickWidget::SizeRootObjectToView);
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), bridge_);
    const auto& setup = shell::CurrentSetup();
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("programName"), QString::fromStdString(setup.name));
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("buildingsFirst"), setup.buildingsFirst);
    formArrows_ = new FormArrows(qmlOverlay_);
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("formArrows"), formArrows_);
    if (view == TabletView::QuickItem) {
        qmlOverlay_->setClearColor(Qt::black);
        qmlOverlay_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/tablet/qml/TabletAndroidView.qml")));
        ConnectQuickViewport();
    } else {
        qmlOverlay_->setAttribute(Qt::WA_AlwaysStackOnTop);
        qmlOverlay_->setClearColor(Qt::transparent);
        qmlOverlay_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/tablet/qml/TabletOverlay.qml")));
    }

    connect(bridge_, &TabletBridge::SketchUpdated, this, [this]() {
        if (!quickViewport_) {
            // On top, it would cover the panels of commands too. Only the 3D view below it needs that:
            // a sheet or a picture leaves nothing of the overlay transparent.
            qmlOverlay_->setAttribute(Qt::WA_AlwaysStackOnTop, !bridge_->SheetOpen() && !bridge_->RenderOpen());
            update();
        }
    });
    connect(bridge_, &TabletBridge::DocumentMutated, this, &TabletWorkspace::DocumentMutated);
    connect(bridge_, &TabletBridge::StatusMessage, this, &TabletWorkspace::StatusMessage);
}

void TabletWorkspace::ConnectQuickViewport() {
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (const QQuickItem* root = qmlOverlay_->rootObject()) {
        quickViewport_ = root->findChild<QuickVtkViewport*>();
    }
    if (!quickViewport_) {
        return;
    }
    bridge_->SetQuickViewport(quickViewport_);
    connect(quickViewport_, &QuickVtkViewport::Picked, bridge_, &TabletBridge::Picked);
    connect(quickViewport_, &QuickVtkViewport::DatumPicked, bridge_, &TabletBridge::DatumPicked);
    connect(quickViewport_, &QuickVtkViewport::CameraMoved, this, [this](const viewport::CameraState& camera) {
        if (viewport_) {
            // Reaches the bridge through CameraChanged. It must not come back here, where the view
            // may have moved on already.
            cameraFromQuick_ = true;
            viewport_->RestoreCameraState(camera);
            cameraFromQuick_ = false;
        } else {
            bridge_->UpdateCamera(camera);
        }
    });
    connect(bridge_, &TabletBridge::SelectionUpdated, quickViewport_, [this]() {
        quickViewport_->SetSelectedItems(bridge_->SelectedItems());
        quickViewport_->SelectDatum(bridge_->SelectedDatum());
    });
#endif
}

void TabletWorkspace::SyncDocument() {
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quickViewport_) {
        quickViewport_->SyncDocument(session_);
    }
#endif
    bridge_->UpdateDocument();
}

void TabletWorkspace::AttachViewport(viewport::ViewportWidget* vp) {
    viewport_ = vp;
    formArrows_->Attach(vp);
    if (!viewport_) {
        bridge_->SetViewport(nullptr);
        return;
    }
    viewport_->setParent(this);
    PlaceViewport();
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quickViewport_ && viewport_->HasFramedCamera()) {
        quickViewport_->RestoreCameraState(viewport_->CaptureCameraState());
    }
#endif
    connect(viewport_, &viewport::ViewportWidget::SelectionChanged,
            bridge_, &TabletBridge::UpdateSelection, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::CameraChanged,
            bridge_, &TabletBridge::UpdateCamera, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::ExplodedViewShown,
            bridge_, &TabletBridge::PutArrowsAway, Qt::UniqueConnection);
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quickViewport_) {
        // The panels of the desktop's commands show their previews in the shared viewport.
        connect(viewport_, &viewport::ViewportWidget::CameraChanged,
                this, &TabletWorkspace::FollowCamera, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::PreviewShown,
                quickViewport_, &QuickVtkViewport::ShowPreview, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::PreviewCleared,
                quickViewport_, &QuickVtkViewport::ClearPreview, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::BodiesShifted,
                quickViewport_, &QuickVtkViewport::SetBodyShifts, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::ExplodedViewShown,
                quickViewport_, &QuickVtkViewport::SetExplodedView, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::StandInShown,
                quickViewport_, &QuickVtkViewport::SetStandIn, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::StandInMoved,
                quickViewport_, &QuickVtkViewport::MoveStandIn, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::ColoredPartsShown,
                quickViewport_, &QuickVtkViewport::SetColoredParts, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::SectionShown,
                quickViewport_, &QuickVtkViewport::SetSection, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::GuidesShown,
                quickViewport_, &QuickVtkViewport::SetGuides, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::BodyLooksChanged,
                quickViewport_, &QuickVtkViewport::SetBodyLooks, Qt::UniqueConnection);
        connect(viewport_, &viewport::ViewportWidget::CenterMarked,
                quickViewport_, &QuickVtkViewport::SetCenterMark, Qt::UniqueConnection);
        // The desktop's commands move the part, wherever the finger is.
        connect(quickViewport_, &QuickVtkViewport::BodyDragStarted,
                viewport_, &viewport::ViewportWidget::BodyDragStarted, Qt::UniqueConnection);
        connect(quickViewport_, &QuickVtkViewport::BodyDragged,
                viewport_, &viewport::ViewportWidget::BodyDragged, Qt::UniqueConnection);
        connect(quickViewport_, &QuickVtkViewport::BodyDragFinished,
                viewport_, &viewport::ViewportWidget::BodyDragFinished, Qt::UniqueConnection);
    }
#endif
    bridge_->SetViewport(viewport_);
    bridge_->SetShown(true);
}

void TabletWorkspace::FollowCamera(const viewport::CameraState& camera) {
#if defined(SPARK3D_HAS_QUICK_VTK)
    // A sketch turns the shared viewport, also when this view is the one on show.
    if (quickViewport_ && viewport_ && !cameraFromQuick_) {
        quickViewport_->RestoreCameraState(camera);
    }
#else
    Q_UNUSED(camera);
#endif
}

void TabletWorkspace::ReleaseViewport() {
    if (viewport_) {
        bridge_->SetShown(false);
        formArrows_->Attach(nullptr);
        viewport_ = nullptr;
    }
}

void TabletWorkspace::PlaceViewport() {
    if (viewport_) {
        viewport_->setGeometry(rect());
        viewport_->setVisible(quickViewport_ == nullptr);
    }
    qmlOverlay_->setGeometry(rect());
    qmlOverlay_->raise();
    // The keyboard on the screen changes the size of the window. An open panel must stay in front.
    for (auto* panel : findChildren<QDialog*>(Qt::FindDirectChildrenOnly)) {
        if (!panel->isWindow()) {
            panel->raise();
        }
    }
}

bool TabletWorkspace::GoBack() {
    for (auto* panel : findChildren<QDialog*>(Qt::FindDirectChildrenOnly)) {
        if (!panel->isWindow() && panel->isVisible()) {
            panel->close();
            return true;
        }
    }
    QVariant closed;
    if (auto* page = qmlOverlay_->rootObject()) {
        auto* touch = page->objectName() == QLatin1String("touchInterface") ? page : page->findChild<QQuickItem*>(QStringLiteral("touchInterface"));
        QMetaObject::invokeMethod(touch, "goBack", Q_RETURN_ARG(QVariant, closed));
    }
    return closed.toBool();
}

void TabletWorkspace::childEvent(QChildEvent* event) {
    QWidget::childEvent(event);
    if (event->type() == QEvent::ChildPolished && qobject_cast<QDialog*>(event->child())) {
        event->child()->installEventFilter(this);
    }
}

bool TabletWorkspace::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::Move:
    case QEvent::Resize:
        if (const auto* panel = qobject_cast<QDialog*>(watched); panel && panel->parentWidget() == this) {
            const bool shows = event->type() != QEvent::Hide && (event->type() == QEvent::Show || panel->isVisible());
            bridge_->SetCovered(shows ? panel->geometry() : QRect());
        }
        break;
    default: break;
    }
    return QWidget::eventFilter(watched, event);
}

void TabletWorkspace::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    PlaceViewport();
}

} // namespace spark3d::ui::tablet
