#include "spark3d/ui/phone/phone_window.hpp"

#include "spark3d/ui/phone/phone_model.hpp"
#include "spark3d/ui/phone/sheet_view.hpp"
#include "spark3d/ui/tablet/icon_provider.hpp"
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <QKeyEvent>
#include <QPalette>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWidget>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QVariant>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitPhoneResources() {
    Q_INIT_RESOURCE(tablet_resources);
    Q_INIT_RESOURCE(phone_resources);
}

namespace spark3d::ui::phone {

using tablet::QuickVtkViewport;
using tablet::TabletBridge;

PhoneWindow::PhoneWindow(const QString& folder, QWidget* parent)
    : QMainWindow(parent) {
    InitPhoneResources();
    setWindowTitle(QStringLiteral("Spark Designer"));
    resize(412, 892);
    // Shows beside the camera hole and the system bars.
    QPalette colors = palette();
    colors.setColor(QPalette::Window, Qt::white);
    setPalette(colors);

    qmlRegisterType<QuickVtkViewport>("Spark3D.Viewport", 1, 0, "SparkQuickVtkViewport");
    qmlRegisterType<SheetView>("Spark3D.Phone", 1, 0, "SheetView");
    view_ = new QQuickWidget(this);
    tablet::AddIconProvider(*view_->engine());
    // Both belong to the QML widget, which deletes its bindings before its children.
    bridge_ = new TabletBridge(session_, view_);
    bridge_->SetViewOnly(true);
    const QString own = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/models");
    model_ = new PhoneModel(session_, folder.isEmpty() ? own : folder, view_);
    view_->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), bridge_);
    view_->rootContext()->setContextProperty(QStringLiteral("phone"), model_);
    view_->setResizeMode(QQuickWidget::SizeRootObjectToView);
    view_->setClearColor(Qt::white);
    view_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/phone/qml/PhoneInterface.qml")));
    setCentralWidget(view_);
    view_->setFocus();
    view_->installEventFilter(this);

    if (const auto* root = view_->rootObject()) {
        viewport_ = root->findChild<QuickVtkViewport*>();
    }
    if (!viewport_) {
        return;
    }
    bridge_->SetQuickViewport(viewport_);
    connect(viewport_, &QuickVtkViewport::Picked, bridge_, &TabletBridge::Picked);
    connect(viewport_, &QuickVtkViewport::CameraMoved, bridge_, &TabletBridge::UpdateCamera);
    connect(bridge_, &TabletBridge::SelectionUpdated, viewport_, [this]() {
        viewport_->SetSelectedItems(bridge_->SelectedItems());
    });
    // A finish covers the colors of the file, and Plain brings them back.
    connect(bridge_, &TabletBridge::FinishChosen, viewport_, [this](const QString& id) {
        viewport_->SetBodyLooks(id == QLatin1String("default") ? looks_ : std::vector<viewport::BodyLook>{});
    });
    connect(model_, &PhoneModel::loaded, this, &PhoneWindow::Show);
    connect(model_, &PhoneModel::Closed, this, [this]() { Show({}, {}, {}); });
    connect(model_, &PhoneModel::Changed, this, [this]() {
        if (!model_->Busy() && !model_->Opened()) {
            isForOtherApp_ = false;
        }
    });
    connect(model_, &PhoneModel::Message, bridge_, &TabletBridge::ShowToast);
}

void PhoneWindow::Show(const std::vector<viewport::BodyGeometry>& bodies, const std::string& finish,
                       const std::vector<viewport::BodyLook>& looks) {
    bridge_->StartOver();
    viewport_->SyncDocument(session_, bodies);
    viewport_->ApplyAppearancePreset(finish);
    looks_ = looks;
    viewport_->SetBodyLooks(looks_);
    bridge_->UpdateDocument();
    if (!bodies.empty()) {
        bridge_->setView(QStringLiteral("home"));
    }
}

void PhoneWindow::SetVault(QObject* vault, const QUrl& page) {
    view_->rootContext()->setContextProperty(QStringLiteral("vault"), vault);
    model_->SetVaultPage(vault ? page : QUrl());
}

void PhoneWindow::OpenUrl(const QUrl& url) {
    if (QThread::currentThread() != thread()) { // Android delivers it on its own thread.
        QMetaObject::invokeMethod(this, [this, url]() { OpenUrl(url); }, Qt::QueuedConnection);
        return;
    }
    model_->Open({url.isLocalFile() ? url.toLocalFile() : url.toString(QUrl::FullyEncoded)});
    isForOtherApp_ = true;
}

bool PhoneWindow::StepBack() {
    QVariant handled;
    QMetaObject::invokeMethod(view_->rootObject(), "goBack", Q_RETURN_ARG(QVariant, handled));
    return handled.toBool();
}

bool PhoneWindow::GoBack() {
    if (model_->Busy()) {
        return false;
    }
    const bool wasForOther = isForOtherApp_ && model_->Opened();
    if (!StepBack()) {
        close();
    }
    return !wasForOther || model_->Opened();
}

bool PhoneWindow::eventFilter(QObject* watched, QEvent* event) {
    // The QML widget takes every key, also those that nothing in it wants.
    if (watched == view_ && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Back || key == Qt::Key_Escape) {
            if (event->type() == QEvent::KeyRelease) {
                if (key == Qt::Key_Escape) {
                    StepBack();
                } else {
                    event->setAccepted(GoBack());
                }
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

} // namespace spark3d::ui::phone
