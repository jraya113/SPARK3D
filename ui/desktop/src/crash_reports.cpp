#include "spark3d/ui/desktop/crash_reports.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

#ifdef SPARK3D_HAS_CRASH_REPORTS
#include <sentry.h>
#endif

namespace spark3d::ui::desktop {

namespace {

/// The newest first
QFileInfoList ReportsBelow(const QString& folder) {
    QFileInfoList out;
    for (QDirIterator it(folder, {QStringLiteral("*.dmp")}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
        it.next();
        out << it.fileInfo();
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.lastModified() > b.lastModified(); });
    return out;
}

} // namespace

QString CrashReportFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/crash-reports");
}

void TrimCrashReports(const QString& folder, int kept) {
    const auto reports = ReportsBelow(folder);
    for (qsizetype i = std::max(0, kept); i < reports.size(); ++i) {
        QFile::remove(reports[i].absoluteFilePath());
        QFile::remove(reports[i].absolutePath() + QLatin1Char('/') + reports[i].completeBaseName() + QStringLiteral(".meta"));
    }
}

bool StartCrashReports(const QString& folder) {
#ifdef SPARK3D_HAS_CRASH_REPORTS
#ifdef Q_OS_WIN
    const QString handler = QCoreApplication::applicationDirPath() + QStringLiteral("/crashpad_handler.exe");
#else
    const QString handler = QCoreApplication::applicationDirPath() + QStringLiteral("/crashpad_handler");
#endif
    if (!QFile::exists(handler) || !QDir().mkpath(folder)) {
        return false;
    }
    constexpr int kKeptReports = 5; // Each has a few megabytes.
    TrimCrashReports(folder, kKeptReports);
    sentry_options_t* options = sentry_options_new();
    sentry_options_set_dsn(options, ""); // Not even one from the surroundings of the program
    sentry_options_set_auto_session_tracking(options, 0);
    sentry_options_set_release(options, QCoreApplication::applicationVersion().toUtf8().constData());
#ifdef Q_OS_WIN
    sentry_options_set_database_pathw(options, QDir::toNativeSeparators(folder).toStdWString().c_str());
    sentry_options_set_handler_pathw(options, QDir::toNativeSeparators(handler).toStdWString().c_str());
#else
    sentry_options_set_database_path(options, QFile::encodeName(folder).constData());
    sentry_options_set_handler_path(options, QFile::encodeName(handler).constData());
#endif
    return sentry_init(options) == 0;
#else
    Q_UNUSED(folder);
    return false;
#endif
}

void StopCrashReports() {
#ifdef SPARK3D_HAS_CRASH_REPORTS
    sentry_close();
#endif
}

void ShowCrashReports(QWidget* parent) {
    const QString folder = CrashReportFolder();
    const auto reports = ReportsBelow(folder);
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("crashReportsBox"));
    box.setWindowTitle(QCoreApplication::translate("CrashReports", "Crash Reports"));
    if (reports.isEmpty()) {
        box.setText(QCoreApplication::translate("CrashReports", "There are no crash reports on this computer."));
    } else {
        box.setText(QCoreApplication::translate("CrashReports", "%n crash report(s), the last one from %1.", nullptr, static_cast<int>(reports.size()))
                        .arg(QLocale().toString(reports.front().lastModified(), QLocale::ShortFormat)));
        QObject::connect(box.addButton(QCoreApplication::translate("CrashReports", "Open Folder"), QMessageBox::ActionRole), &QPushButton::clicked,
                         &box, [&reports]() { QDesktopServices::openUrl(QUrl::fromLocalFile(reports.front().absolutePath())); });
    }
    box.setInformativeText(QCoreApplication::translate(
        "CrashReports", "SPARK3D writes a report when it crashes, and never sends it. It helps to find the fault. A report holds a part of the "
                        "program's memory, which can include names of folders and pieces of your document. Give it only to people you trust."));
    box.addButton(QMessageBox::Close);
    box.exec();
}

} // namespace spark3d::ui::desktop
