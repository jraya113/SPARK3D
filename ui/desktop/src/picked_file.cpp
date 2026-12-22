#include "picked_file.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>

namespace spark3d::ui::desktop {

namespace {

/// A path in `folder` with the name of the picked file, whose extension tells the core the format.
QString PathFor(const QTemporaryDir& folder, const QString& file) {
    const QString name = QFileInfo(file).fileName();
    return folder.filePath(name.isEmpty() ? QStringLiteral("file") : name);
}

/// Overwrites `to` in place, because a tablet app may not create files next to a picked one.
bool CopyContents(QFile& from, QFile& to) {
    if (!from.open(QIODevice::ReadOnly) || !to.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    qint64 written = 0;
    // Other apps on a tablet may hand over a file without its size, and Qt then calls it at its end
    // from the start.
    for (QByteArray part = from.read(1 << 20); !part.isEmpty(); part = from.read(1 << 20)) {
        if (to.write(part) != part.size()) {
            return false;
        }
        written += part.size();
    }
    if (from.error() != QFileDevice::NoError) {
        return false;
    }
    // Android can open a picked file without emptying it, which would leave the end of a longer
    // old version behind.
    return to.flush() && (to.size() <= written || to.resize(written));
}

} // namespace

PickedFile::PickedFile(const QString& file, bool direct) {
    if (direct) {
        path_ = file;
        return;
    }
    folder_.emplace();
    path_ = PathFor(*folder_, file);
    QFile picked(file);
    QFile copy(path_);
    if (!CopyContents(picked, copy)) {
        copy.remove(); // Half a file could still load, with parts missing.
    }
}

kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write,
    bool direct) {
    if (direct) {
        return write(ToPath(file));
    }
    const QTemporaryDir folder;
    const QString path = PathFor(folder, file);
    auto written = write(ToPath(path));
    if (!written) {
        return written;
    }
    QFile copy(path);
    QFile picked(file);
    if (!CopyContents(copy, picked)) {
        const QString reason = QCoreApplication::translate("PickedFile", "%1 could not be written completely. %2")
                                   .arg(QFileInfo(file).fileName(), picked.errorString());
        return kernel::Result<bool>::Failure(reason.toStdString());
    }
    return written;
}

} // namespace spark3d::ui::desktop
