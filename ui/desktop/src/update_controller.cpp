#include "spark3d/ui/desktop/update_controller.hpp"

#include "app_options.hpp"
#include "settings.hpp"
#include "update_window.hpp"

#include "spark3d/services/updates/this_copy.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QProcess>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>

#include <chrono>

namespace spark3d::ui::desktop {

using namespace services::updates;

namespace {

constexpr QLatin1String kLastLook("updates/lastLook");
constexpr QLatin1String kReopen("updates/reopen");
constexpr QLatin1String kExpected("updates/expected");
constexpr qint64 kHoursBetween = 24;
constexpr std::chrono::seconds kAfterStart{10}; // The start of the program comes first.

} // namespace

UpdateController::UpdateController(DesktopWorkspace& workspace, QNetworkAccessManager* network)
    : QObject(&workspace),
      workspace_(workspace),
      network_(network ? network : new QNetworkAccessManager(this)),
      quiet_(*network_) {
    setObjectName(QStringLiteral("updateController"));
}

UpdateController* UpdateController::Of(const DesktopWorkspace& workspace) { return workspace.findChild<UpdateController*>(); }

Channel UpdateController::ChosenChannel() {
    return Settings().value(QLatin1String(kUpdateReviews), false).toBool() ? Channel::Review : Channel::Stable;
}

bool UpdateController::IsTime(const QDateTime& now) {
    const auto settings = Settings();
    if (!settings.value(QLatin1String(kLookForUpdates), true).toBool()) {
        return false;
    }
    const auto last = settings.value(kLastLook).toDateTime();
    return !last.isValid() || last > now || last.secsTo(now) >= kHoursBetween * 3600;
}

void UpdateController::Start() {
    auto settings = Settings();
    const auto files = settings.value(kReopen).toStringList();
    const QString expected = settings.value(kExpected).toString();
    settings.remove(kReopen);
    settings.remove(kExpected);
    for (const auto& file : files) {
        workspace_.OpenInTab(file);
    }
    const auto own = OwnVersion();
    if (!expected.isEmpty()) {
        if (own && QString::fromStdString(own->Text()) == expected) {
            emit workspace_.StatusMessage(tr("Spark Designer is now version %1.").arg(expected));
        } else {
            workspace_.Refuse(tr("Version %1 was not installed. Close all windows of Spark Designer and calculations that are running, and try again.").arg(expected));
        }
    }
    if (own && IsTime(QDateTime::currentDateTimeUtc())) { // Someone who builds SPARK3D knows what is new.
        QTimer::singleShot(kAfterStart, this, &UpdateController::LookQuietly);
    }
}

void UpdateController::LookQuietly() {
    if (window_) {
        return; // It is looking already.
    }
    Settings().setValue(kLastLook, QDateTime::currentDateTimeUtc());
    quiet_.Look(OwnVersion().value_or(Version{}), ChosenChannel(), [this](const Updater::Found& found) {
        // Without a network it stays quiet, and looks again tomorrow.
        if (found && found.value && Settings().value(QLatin1String(kSkippedUpdate)).toString() != QString::fromStdString(found.value->tag)) {
            Announce(*found.value);
        }
    });
}

void UpdateController::Announce(const Release& release) {
    delete sign_;
    const QString version = QString::fromStdString(release.version.Text());
    sign_ = new QPushButton(tr("Update to %1").arg(version), workspace_.statusBar());
    sign_->setObjectName(QStringLiteral("updateSign"));
    sign_->setFlat(true);
    sign_->setToolTip(tr("There is a new version of Spark Designer. Click to see what is new."));
    connect(sign_, &QPushButton::clicked, this, &UpdateController::ShowWindow);
    workspace_.statusBar()->addPermanentWidget(sign_);
}

void UpdateController::ShowWindow() {
    if (!window_) {
        window_ = new UpdateWindow(*this, &workspace_);
        connect(window_, &UpdateWindow::Skipped, this, [this]() { delete sign_; }, Qt::QueuedConnection); // Not inside its own click
    }
    window_->show();
    window_->raise();
    window_->activateWindow();
}

void UpdateController::KeepOpenFiles(const Version& expected) const {
    QStringList files;
    for (const auto& file : workspace_.OpenFiles(false)) {
        if (!file.isEmpty()) {
            files << file;
        }
    }
    auto settings = Settings();
    settings.setValue(kReopen, files);
    settings.setValue(kExpected, QString::fromStdString(expected.Text()));
}

bool UpdateController::Replace(const Download& download, const Version& version) {
    if (!IsUnchanged(download)) {
        workspace_.Refuse(tr("The download has changed since it was checked. Download it again."));
        return false;
    }
    KeepOpenFiles(version);
    // It asks about unsaved changes, and the person may stay.
    if (!workspace_.window()->close()) {
        auto settings = Settings();
        settings.remove(kReopen);
        settings.remove(kExpected);
        return false;
    }
    // The setup waits until the program has ended, and starts the new one, see packaging/windows/common.nsh.
    if (!QProcess::startDetached(download.file, {QStringLiteral("/S"), QStringLiteral("/UPDATE")})) {
        return false; // The next start says that nothing was installed.
    }
    QCoreApplication::quit(); // Other windows, such as the manual, would keep it open.
    return true;
}

} // namespace spark3d::ui::desktop
