#include "phone_vault.hpp"

#include "colors.hpp"
#include "file_dialogs.hpp"
#include "spark3d/ui/tablet/icon_provider.hpp"

#include <QColor>
#include <QPalette>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWidget>
#include <QUrl>
#include <QVariant>

#include <utility>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitPhoneVaultResources() {
    Q_INIT_RESOURCE(tablet_resources);
    Q_INIT_RESOURCE(vault_resources);
    Q_INIT_RESOURCE(vault_app_resources);
}

namespace spark3d::ui::vault_app {

PhoneVault::PhoneVault(const QString& copies, std::function<void(const QString& file)> open) : viewer_(copies) {
    InitPhoneVaultResources();
    setObjectName(QStringLiteral("phoneVault"));
    setWindowTitle(tr("Spark Vault"));
    resize(412, 892);

    view_ = new QQuickWidget(this);
    tablet::AddIconProvider(*view_->engine());
    view_->rootContext()->setContextProperty(QStringLiteral("vault"), &viewer_);
    view_->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), new NoHelp(view_));
    view_->setResizeMode(QQuickWidget::SizeRootObjectToView);
    view_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/vault_app/qml/PhoneVault.qml")));
    setCentralWidget(view_);
    ShowColors(WantsDark());
    view_->setFocus();
    if (auto* root = view_->rootObject()) {
        connect(root, SIGNAL(finished()), this, SIGNAL(Left()));
        connect(root, SIGNAL(darkWanted(bool)), this, SLOT(SetDark(bool)));
    }
    connect(&viewer_, &vault::VaultViewer::FilesReady, this, [this, open = std::move(open)](const QStringList& files) {
        Say({});
        if (!files.isEmpty()) {
            open(files.front()); // The others are the parts that it uses.
        }
    });
    connect(&viewer_, &vault::VaultViewer::ClientFileWanted, this, [this]() {
        viewer_.UseClientFile(desktop::files::OpenFileName(this, tr("Google client file"), {}, {}));
    }, Qt::QueuedConnection); // The picker must not start inside the tap that asked for it.
}

PhoneVault::~PhoneVault() {
    delete view_; // Its bindings use the viewer, which goes first otherwise.
}

void PhoneVault::SetDark(bool dark) {
    RememberDark(dark);
    ShowColors(dark);
}

void PhoneVault::ShowColors(bool dark) {
    FitSystemBars(dark);
    auto* root = view_->rootObject();
    if (!root) {
        return;
    }
    root->setProperty("dark", dark);
    // Shows beside the camera hole and the system bars.
    const auto behind = root->property("behind").value<QColor>();
    QPalette colors = palette();
    colors.setColor(QPalette::Window, behind);
    setPalette(colors);
    view_->setClearColor(behind);
}

void PhoneVault::Say(const QString& text) {
    if (auto* root = view_->rootObject()) {
        root->setProperty("message", text);
    }
}

bool PhoneVault::GoBack() {
    QVariant handled;
    QMetaObject::invokeMethod(view_->rootObject(), "goBack", Q_RETURN_ARG(QVariant, handled));
    return handled.toBool();
}

} // namespace spark3d::ui::vault_app
