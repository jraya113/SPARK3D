#include "picked_file.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/sha256.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <map>
#include <set>

namespace spark3d::ui::desktop {

namespace {

/// Where a new temporary folder goes. A tablet can clear the folder for all of them away.
QString TemporaryPlace() {
    const QString all = QDir::tempPath();
    QDir().mkpath(all);
    return all + QStringLiteral("/spark3d-file-XXXXXX");
}

/// A path in `folder` with the name of the picked file, whose extension tells the core the format.
/// QTemporaryDir gives no path at all when it could not be made. The core would then complain about
/// the format, so this names a place where no file can be.
QString PathFor(const QTemporaryDir& folder, const QString& file) {
    const QString name = NameWithEnding(file);
    const QString shown = name.isEmpty() ? QStringLiteral("file") : name;
    return folder.isValid() ? folder.filePath(shown) : QDir::tempPath() + QStringLiteral("/no folder/") + shown;
}

/// The place for the copy of a file of SPARK3D, always the same one while the program runs. An assembly names the parts
/// inside its own file by that place, so saving has to use the same one as opening. Empty for all other files.
QString KeptPathFor(const QString& file) {
    const QString name = NameWithEnding(file);
    if (package::OwnFileOf(name.toStdString()) == package::OwnFile::None) {
        return {};
    }
    static std::map<QString, QTemporaryDir> places; // One in all, but tests move the place for temporary files.
    const QString place = TemporaryPlace();
    const auto all = places.try_emplace(place, place).first;
    if (!all->second.isValid()) {
        places.erase(all); // It may work the next time.
        return {};
    }
    const QString folder = all->second.filePath(QString::fromStdString(package::Sha256(file.toStdString())));
    return QDir().mkpath(folder) ? folder + QLatin1Char('/') + name : QString();
}

QString NoFolder(const QString& file, const QTemporaryDir& folder) {
    return QCoreApplication::translate("PickedFile", "There is no place for a temporary copy of %1. %2")
        .arg(picked::NameOf(file), folder.errorString());
}

/// Overwrites `to` in place, because a tablet app may not create files next to a picked one.
bool CopyContents(QIODevice& from, QFile& to) {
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
    if (const auto* file = qobject_cast<const QFile*>(&from); file && file->error() != QFileDevice::NoError) {
        return false;
    }
    // Android can open a picked file without emptying it, which would leave the end of a longer
    // old version behind.
    return to.flush() && (to.size() <= written || to.resize(written));
}

/// The files that got only a part of the last save. Their whole content is still in the copy.
std::set<QString>& HalfWritten() {
    static std::set<QString> files;
    return files;
}

/// Saving one document of a file keeps the others, so they have to be in the copy. Gives why they cannot be read, or nothing.
QString BringOthers(const QString& file, const QString& path) {
    if (HalfWritten().contains(file) && QFileInfo::exists(path)) {
        return {};
    }
    if (!IsFileAddress(file) && !QFileInfo::exists(file)) {
        QFile::remove(path);
        return {};
    }
    // The old copy stays whole when this fails, because an open assembly still uses the parts in it.
    picked::File before(file);
    QFile fresh(path + QStringLiteral(".new"));
    if (!CopyContents(before, fresh)) {
        const QString reason = before.error() != QFileDevice::NoError ? before.errorString() : fresh.errorString();
        fresh.remove();
        return QCoreApplication::translate("PickedFile", "%1 could not be read, so it was not changed. Its other documents would be lost. %2")
            .arg(picked::NameOf(file), reason);
    }
    fresh.close();
    QFile::remove(path);
    if (fresh.size() == 0) { // Android makes an empty file for a new name.
        fresh.remove();
        return {};
    }
    return fresh.rename(path) ? QString() : fresh.errorString();
}

} // namespace

bool CoreCanOpen([[maybe_unused]] const QString& file) {
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    const QString own = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return !own.isEmpty() && QDir::cleanPath(file).startsWith(QDir::cleanPath(own) + QLatin1Char('/'));
#else
    return true;
#endif
}

bool IsFileAddress(const QString& file) {
    return picked::IsAddress(file);
}

QString ShownFile(const QString& file) {
    // Android looks the name up, because the address does not always hold it.
    const QString name = IsFileAddress(file) ? picked::NameOf(file) : QString();
    return name.isEmpty() ? file : name;
}

QString NameWithEnding(const QString& file) {
    return QString::fromStdString(package::WithEndingLast(picked::NameOf(file).toStdString()));
}

PickedFile::PickedFile(const QString& file, bool direct) {
    if (direct) {
        path_ = file;
        return;
    }
    path_ = KeptPathFor(file);
    if (path_.isEmpty()) {
        folder_.emplace(TemporaryPlace());
        path_ = PathFor(*folder_, file);
        if (!folder_->isValid()) {
            error_ = NoFolder(file, *folder_);
            return;
        }
    }
    HalfWritten().erase(file);
    picked::File original(file);
    QFile copy(path_);
    if (!CopyContents(original, copy)) {
        const QString reason = original.error() != QFileDevice::NoError ? original.errorString() : copy.errorString();
        error_ = QCoreApplication::translate("PickedFile", "%1 could not be read. %2").arg(picked::NameOf(file), reason);
        copy.remove(); // Half a file could still load, with parts missing.
    }
}

kernel::Result<QString> FileToLink(const QString& file, bool direct) {
    using Out = kernel::Result<QString>;
    if (direct) {
        return Out::Success(file);
    }
    const PickedFile picked(file, false);
    if (!picked.Error().isEmpty()) {
        return Out::Failure(picked.Error().toStdString());
    }
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/linked/") +
                           QString::fromStdString(package::Sha256(file.toStdString()));
    const QString path = folder + QLatin1Char('/') + QFileInfo(picked.ReadablePath()).fileName();
    QFile from(picked.ReadablePath());
    QFile fresh(path + QStringLiteral(".new"));
    const bool copied = QDir().mkpath(folder) && CopyContents(from, fresh);
    fresh.close();
    // The old copy stays whole until the new one is, because an open assembly may use it.
    if (!copied || (QFile::exists(path) && !QFile::remove(path)) || !fresh.rename(path)) {
        const QString reason = fresh.errorString();
        fresh.remove();
        return Out::Failure(QCoreApplication::translate("PickedFile", "%1 could not be copied for this document. %2").arg(picked::NameOf(file), reason).toStdString());
    }
    return Out::Success(path);
}

kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write,
    bool direct) {
    if (direct) {
        return write(ToPath(file));
    }
    const QTemporaryDir folder(TemporaryPlace());
    if (!folder.isValid()) {
        return kernel::Result<bool>::Failure(NoFolder(file, folder).toStdString());
    }
    const QString kept = KeptPathFor(file);
    const QString path = kept.isEmpty() ? PathFor(folder, file) : kept;
    if (package::OwnFileOf(path.toStdString()) == package::OwnFile::Any) {
        if (const QString problem = BringOthers(file, path); !problem.isEmpty()) {
            return kernel::Result<bool>::Failure(problem.toStdString());
        }
    }
    auto written = write(ToPath(path));
    if (!written) {
        return written;
    }
    QFile copy(path);
    picked::File target(file);
    if (!CopyContents(copy, target)) {
        HalfWritten().insert(file);
        const QString reason = QCoreApplication::translate("PickedFile", "%1 could not be written completely. %2")
                                   .arg(picked::NameOf(file), target.errorString());
        return kernel::Result<bool>::Failure(reason.toStdString());
    }
    HalfWritten().erase(file);
    return written;
}

kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write) {
    return WritePickedFile(file, write, CoreCanOpen(file));
}

kernel::Result<bool> WritePickedText(const QString& file, const QByteArray& text, bool canWriteBeside) {
    using Out = kernel::Result<bool>;
    if (canWriteBeside) {
        QSaveFile out(file);
        const bool written = out.open(QIODevice::WriteOnly) && out.write(text) == text.size() && out.commit();
        return written ? Out::Success(true) : Out::Failure(out.errorString().toStdString());
    }
    // Not QSaveFile's own way to write directly: it also sets the permissions of the file at the end, and a tablet
    // can refuse that although everything is written.
    QBuffer from;
    from.setData(text);
    picked::File to(file);
    return CopyContents(from, to) ? Out::Success(true) : Out::Failure(to.errorString().toStdString());
}

} // namespace spark3d::ui::desktop
