#pragma once

#include "picked_file.hpp"
#include "settings.hpp"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

/// Windows that ask for a file or a folder. Without a folder of their own they start where the last one ended, and
/// the first one in Documents. Otherwise they would start in the program's folder, where an update removes files.
namespace spark3d::ui::desktop::files {

inline constexpr const char* kLastFolder = "files/lastFolder";

[[nodiscard]] inline QString StartFolder() {
    const QString last = Settings().value(QLatin1String(kLastFolder)).toString();
    return !last.isEmpty() && QFileInfo(last).isDir() ? last : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

/// The place to start at: `wanted` when it says a folder, otherwise the file of that name in StartFolder.
[[nodiscard]] inline QString StartAt(const QString& wanted) {
    if (QDir::isAbsolutePath(wanted) || IsFileAddress(wanted)) {
        return wanted;
    }
    const QString folder = StartFolder();
    return wanted.isEmpty() || wanted == QLatin1String(".") ? folder : QDir(folder).filePath(wanted);
}

inline void RememberFolder(const QString& folder) {
    if (QDir::isAbsolutePath(folder)) {
        Settings().setValue(QLatin1String(kLastFolder), folder);
    }
}

inline QString RememberFolderOf(const QString& file) {
    if (!file.isEmpty()) {
        RememberFolder(QFileInfo(file).path());
    }
    return file;
}

/// Android's window for files knows types and no endings. Qt makes a type of each ending, but Android has none for
/// .dxf and many others, and then grays those files out. So it offers all files there, and the reader refuses others.
#ifdef Q_OS_ANDROID
inline constexpr bool kFilterHidesGoodFiles = true;
#else
inline constexpr bool kFilterHidesGoodFiles = false;
#endif

[[nodiscard]] inline QString FilterToOpen(const QString& filter, bool hidesGoodFiles = kFilterHidesGoodFiles) {
    return hidesGoodFiles ? QString() : filter;
}

[[nodiscard]] inline QString OpenFileName(QWidget* parent, const QString& title, const QString& start = {}, const QString& filter = {},
                                          QString* chosen = nullptr) {
    return RememberFolderOf(QFileDialog::getOpenFileName(parent, title, StartAt(start), FilterToOpen(filter), chosen));
}

[[nodiscard]] inline QStringList OpenFileNames(QWidget* parent, const QString& title, const QString& start = {}, const QString& filter = {}) {
    const QStringList picked = QFileDialog::getOpenFileNames(parent, title, StartAt(start), FilterToOpen(filter));
    if (!picked.isEmpty()) {
        RememberFolderOf(picked.front());
    }
    return picked;
}

[[nodiscard]] inline QString SaveFileName(QWidget* parent, const QString& title, const QString& start = {}, const QString& filter = {},
                                          QString* chosen = nullptr) {
    return RememberFolderOf(QFileDialog::getSaveFileName(parent, title, StartAt(start), filter, chosen));
}

[[nodiscard]] inline QString ExistingDirectory(QWidget* parent, const QString& title, const QString& start = {}) {
    const QString folder = QFileDialog::getExistingDirectory(parent, title, StartAt(start));
    RememberFolder(folder);
    return folder;
}

/// For the windows that need more settings than the functions above have.
class Dialog : public QFileDialog {
public:
    Dialog(QWidget* parent, const QString& title, const QString& start, const QString& filter)
        : QFileDialog(parent, title, StartAt(start), filter) {
        QObject::connect(this, &QFileDialog::fileSelected, this, [](const QString& file) { RememberFolderOf(file); });
    }

    /// The ending for a name typed without one. The window adds it itself, so that it can ask before replacing that
    /// very file. Where it returns addresses, Qt would add the ending to the address, and the file could not be
    /// written. The name suggested with selectFile has to bring its ending there.
    void SetEnding(const QString& ending, bool returnsAddresses = !kCoreCanOpenPickedFiles) {
        if (!returnsAddresses) {
            QFileDialog::setDefaultSuffix(ending);
        }
    }
    void setDefaultSuffix(const QString&) = delete; // SetEnding
};

} // namespace spark3d::ui::desktop::files
