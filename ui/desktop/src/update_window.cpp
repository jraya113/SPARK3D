#include "update_window.hpp"

#include "settings.hpp"

#include "spark3d/ui/desktop/update_controller.hpp"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

using namespace services::updates;

namespace {

constexpr const char* kPage = "https://github.com/jraya113/SPARK3D/releases";
constexpr int kPkexecRefused = 126; // The person closed the question for the password.
constexpr int kPermille = 1000;

/// Setups stay where only SPARK3D looks. Folders to unpack go where people look for downloads.
QString FolderFor(Kind kind) {
    if (kind == Kind::AppImage) { // Beside the old file, when that is possible
        const QFileInfo folder(QFileInfo(qEnvironmentVariable("APPIMAGE")).absolutePath());
        if (folder.isWritable()) {
            return folder.filePath();
        }
    }
    const bool isInstalled = kind == Kind::WindowsSetup || IsSystemPackage(kind);
    return isInstalled ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/updates")
                       : QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

/// Setups of earlier updates have done their work.
void RemoveOldSetups(const QString& keep) {
    const auto files = QDir(FolderFor(Kind::WindowsSetup)).entryInfoList({QStringLiteral("Spark-Designer-*"), QStringLiteral("SPARK3D-*")}, QDir::Files);
    for (const auto& file : files) {
        if (file.fileName() != keep) {
            QFile::remove(file.absoluteFilePath());
        }
    }
}

} // namespace

UpdateWindow::UpdateWindow(UpdateController& controller, QWidget* parent)
    : QDialog(parent),
      controller_(controller),
      updater_(*controller.network_),
      kind_(KindOf(QCoreApplication::applicationDirPath())) {
    setObjectName(QStringLiteral("updateWindow"));
    setWindowTitle(tr("Check for Updates"));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(560, 460);
    auto* layout = new QVBoxLayout(this);
    text_ = new QLabel(this);
    text_->setObjectName(QStringLiteral("updateText"));
    text_->setTextFormat(Qt::PlainText);
    text_->setWordWrap(true);
    layout->addWidget(text_);
    notes_ = new QTextBrowser(this);
    notes_->setObjectName(QStringLiteral("updateNotes"));
    notes_->setOpenExternalLinks(true);
    layout->addWidget(notes_, 1);
    progress_ = new QProgressBar(this);
    progress_->setRange(0, kPermille);
    layout->addWidget(progress_);

    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text) {
        auto* made = new QPushButton(text, this);
        made->setObjectName(QLatin1String(name));
        made->setAutoDefault(false);
        return made;
    };
    skip_ = button("skipUpdate", tr("Skip This Version"));
    page_ = button("updatePage", tr("Show on GitHub"));
    go_ = button("goOnWithUpdate", {});
    go_->setDefault(true);
    auto* close = button("closeUpdate", tr("Close"));
    row->addWidget(skip_);
    row->addWidget(page_);
    row->addStretch();
    row->addWidget(go_);
    row->addWidget(close);
    layout->addLayout(row);
    connect(go_, &QPushButton::clicked, this, &UpdateWindow::GoOn);
    connect(page_, &QPushButton::clicked, this, &UpdateWindow::OpenPage);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(skip_, &QPushButton::clicked, this, [this]() {
        Settings().setValue(QLatin1String(kSkippedUpdate), QString::fromStdString(release_->tag));
        emit Skipped();
        this->close();
    });
    Look();
}

void UpdateWindow::Say(const QString& text, const QString& next) {
    text_->setText(text);
    go_->setText(next);
    go_->setVisible(!next.isEmpty());
    notes_->setVisible(release_.has_value());
    skip_->setVisible(release_.has_value() && OwnVersion().has_value());
    page_->setVisible(next_ != Next::Page);
    progress_->hide();
}

void UpdateWindow::Look() {
    release_.reset();
    Say(tr("Looking for a new version on GitHub..."), {});
    updater_.Look(OwnVersion().value_or(Version{}), UpdateController::ChosenChannel(), [this](const Updater::Found& found) { Take(found); });
}

void UpdateWindow::Take(const Updater::Found& found) {
    if (!found) {
        next_ = Next::Look;
        Say(QString::fromStdString(found.error) + QLatin1Char('.'), tr("Try Again"));
        return;
    }
    const auto own = OwnVersion();
    release_ = found.value;
    if (!release_) {
        next_ = Next::Look;
        Say(own ? tr("This is version %1, and there is no newer one.").arg(QString::fromStdString(own->Text())) : tr("There is no released version yet."), {});
        return;
    }
    notes_->setMarkdown(QString::fromStdString(release_->notes));
    const QString version = QString::fromStdString(release_->version.Text());
    const Package* package = release_->Find(PackageName(kind_, release_->tag));
    // Nothing that was not checked gets onto the computer by itself.
    if (!own || !updater_.CanCheck() || !package || !release_->Find(kSignatureFile)) {
        next_ = Next::Page;
        Say(own ? tr("Version %1 is there. You have version %2. Its page on GitHub has the download.").arg(version, QString::fromStdString(own->Text()))
                : tr("The newest version is %1. This copy of Spark Designer was built from the source code, so it is not known whether it is older.").arg(version),
            tr("Open Download Page"));
        return;
    }
    next_ = Next::Download;
    Say(tr("Version %1 is there. You have version %2. The download has %3.")
            .arg(version, QString::fromStdString(own->Text()), QLocale().formattedDataSize(package->size, 0, QLocale::DataSizeSIFormat)),
        tr("Download"));
}

void UpdateWindow::GoOn() {
    switch (next_) {
    case Next::Look:
        Look();
        break;
    case Next::Page:
        OpenPage();
        break;
    case Next::Download:
        Get();
        break;
    case Next::Install:
        Install();
        break;
    }
}

void UpdateWindow::OpenPage() const {
    QDesktopServices::openUrl(QUrl(release_ ? QString::fromStdString(release_->page) : QString::fromLatin1(kPage)));
}

void UpdateWindow::ShowProgress(qint64 received, qint64 all) {
    progress_->setValue(all > 0 ? static_cast<int>(received * kPermille / all) : 0);
}

void UpdateWindow::Get() {
    const std::string package = PackageName(kind_, release_->tag);
    RemoveOldSetups(QString::fromStdString(package));
    Say(tr("Downloading version %1. You can go on working.").arg(QString::fromStdString(release_->version.Text())), {});
    progress_->setValue(0);
    progress_->show();
    updater_.Get(*release_, package, FolderFor(kind_), [this](qint64 received, qint64 all) { ShowProgress(received, all); },
                 [this](const kernel::Result<Download>& done) {
        if (!done) {
            next_ = Next::Download;
            Say(QString::fromStdString(done.error) + QLatin1Char('.'), tr("Try Again"));
            return;
        }
        download_ = done.value;
        next_ = Next::Install;
        const QString checked = tr("The download is complete, and its signature is right.");
        if (kind_ == Kind::WindowsSetup) {
            Say(checked + QLatin1Char(' ') + tr("Spark Designer closes, is replaced, and opens your documents again. This takes a minute or two."),
                tr("Install and Restart"));
        } else if (IsSystemPackage(kind_)) {
            Say(checked + QLatin1Char(' ') + tr("Your system asks for your password before it installs it."), tr("Install"));
        } else if (kind_ == Kind::AppImage) {
            QFile file(download_->file);
            file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
            Say(checked + QLatin1Char(' ') + tr("Close this window of Spark Designer and start %1 in its place. Then you can delete the old file.").arg(QFileInfo(file).fileName()),
                tr("Show in Folder"));
        } else {
            Say(checked + QLatin1Char(' ') + tr("Unpack %1, and use the new folder in place of the old one.").arg(QFileInfo(download_->file).fileName()),
                tr("Show in Folder"));
        }
    });
}

void UpdateWindow::Install() {
    if (kind_ == Kind::WindowsSetup) {
        static_cast<void>(controller_.Replace(*download_, release_->version)); // When it works, this window is closed.
    } else if (IsSystemPackage(kind_)) {
        InstallPackage();
    } else {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(download_->file).absolutePath()));
    }
}

void UpdateWindow::InstallPackage() {
    if (!IsUnchanged(*download_)) {
        next_ = Next::Download;
        Say(tr("The download has changed since it was checked."), tr("Download"));
        return;
    }
    const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
    QStringList command;
    for (QStringList next : InstallCommands(kind_, download_->file)) {
        if (const QString program = QStandardPaths::findExecutable(next.takeFirst()); command.isEmpty() && !program.isEmpty()) {
            command = QStringList{program} + next;
        }
    }
    if (pkexec.isEmpty() || command.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(download_->file).absolutePath()));
        Say(tr("This system has no window that asks for the password. Install the file %1 yourself.").arg(QFileInfo(download_->file).fileName()), {});
        return;
    }
    Say(tr("Installing..."), {});
    auto* installing = new QProcess(this);
    installing->setProcessChannelMode(QProcess::MergedChannels);
    connect(installing, &QProcess::finished, this, [this, installing](int code, QProcess::ExitStatus status) {
        installing->deleteLater();
        if (status == QProcess::NormalExit && code == 0) {
            Say(tr("Version %1 is installed. Save your work and start Spark Designer again to use it.").arg(QString::fromStdString(release_->version.Text())), {});
            skip_->hide();
            return;
        }
        const QString last = QString::fromLocal8Bit(installing->readAll()).trimmed().section(QLatin1Char('\n'), -1);
        Say(code == kPkexecRefused ? tr("Nothing was installed.") : tr("The system did not install it: %1").arg(last), tr("Install"));
    });
    installing->start(pkexec, command);
}

} // namespace spark3d::ui::desktop
