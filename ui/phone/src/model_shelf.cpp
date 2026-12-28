#include "spark3d/ui/phone/model_shelf.hpp"

#include "spark3d/package/file_names.hpp"
#include "spark3d/ui/files/picked_address.hpp"
#include "spark3d/ui/phone/model_loader.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace spark3d::ui::phone {

namespace fs = std::filesystem;

namespace {

/// An assembly may name parts as "../../parts/bolt.spark3d". Its copy lies this deep, so that such
/// parts still have a place inside the entry.
constexpr const char* kDeep = "w/w/w/w/w/w";
constexpr const char* kInfo = "info.json";
constexpr int kDeepestFolder = 5;
constexpr std::size_t kMostDocuments = 5000;

fs::path ToPath(const QString& file) {
    return fs::path(file.toStdU16String());
}

QString ToText(const fs::path& path) {
    return QString::fromStdU16String(path.generic_u16string());
}

bool Copy(const QString& from, const QString& to) {
    picked::File in(from);
    QSaveFile out(to); // Half a file never stays behind.
    if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) {
        return false;
    }
    // Another app may hand over a file without its size, and Qt then calls it at its end from the start.
    for (QByteArray part = in.read(1 << 20); !part.isEmpty(); part = in.read(1 << 20)) {
        if (out.write(part) != part.size()) {
            return false;
        }
    }
    return in.error() == QFileDevice::NoError && out.commit();
}

bool WriteInfo(const QString& folder, const ModelShelf::Entry& entry) {
    QSaveFile out(folder + QLatin1Char('/') + QLatin1String(kInfo));
    const QJsonObject info{{QStringLiteral("file"), entry.file},
                           {QStringLiteral("source"), entry.source},
                           {QStringLiteral("opened"), entry.opened.toString(Qt::ISODateWithMs)}};
    return out.open(QIODevice::WriteOnly) && out.write(QJsonDocument(info).toJson()) > 0 && out.commit();
}

/// How many folders above the file have the same name in both places.
int FoldersInCommon(const fs::path& wanted, const QStringList& folders) {
    int same = 0;
    fs::path above = wanted.parent_path();
    for (auto it = folders.crbegin(); it != folders.crend() && above.has_filename(); ++it, above = above.parent_path()) {
        if (it->compare(ToText(above.filename()), Qt::CaseInsensitive) != 0) {
            break;
        }
        ++same;
    }
    return same;
}

/// The same file with a new ending, while the assembly still asks for the old one.
bool IsRenamed(const QString& wanted, const QString& found) {
    using package::OwnFile;
    const auto kind = [](const QString& name) { return package::OwnFileOf(name.toStdString()); };
    const auto old = kind(wanted);
    const bool wasOld = package::HasOldEnding(wanted.toStdString());
    const bool fits = old == OwnFile::Model ? package::IsModel(kind(found)) : old != OwnFile::None && old == kind(found);
    return wasOld && fits && QFileInfo(wanted).completeBaseName().compare(QFileInfo(found).completeBaseName(), Qt::CaseInsensitive) == 0;
}

void Collect(const QString& folder, const QStringList& above, std::vector<FoundFile>& out) {
    // Android's document folders have no paths to walk along, only entries with an address.
    const auto entries = QDir(folder).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto& entry : entries) {
        if (out.size() >= kMostDocuments) {
            return;
        }
        if (entry.isDir()) {
            if (above.size() < kDeepestFolder && !entry.isSymLink()) {
                Collect(entry.filePath(), above + QStringList{entry.fileName()}, out);
            }
        } else if (IsOwnFile(ToPath(entry.fileName()))) {
            out.push_back({entry.filePath(), entry.fileName(), above});
        }
    }
}

} // namespace

ModelShelf::ModelShelf(QString folder)
    : folder_(std::move(folder)) {}

QString ModelShelf::FolderOf(const QString& id) const {
    return folder_ + QLatin1Char('/') + id;
}

std::vector<ModelShelf::Entry> ModelShelf::Entries() const {
    std::vector<Entry> out;
    for (const auto& id : QDir(folder_).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile file(FolderOf(id) + QLatin1Char('/') + QLatin1String(kInfo));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const auto info = QJsonDocument::fromJson(file.readAll()).object();
        Entry entry{id, info[QStringLiteral("file")].toString(), info[QStringLiteral("source")].toString(),
                    QDateTime::fromString(info[QStringLiteral("opened")].toString(), Qt::ISODateWithMs), {}};
        const QString path = FolderOf(id) + QLatin1Char('/') + QLatin1String(kDeep) + QLatin1Char('/') + entry.file;
        entry.path = ToPath(path);
        if (!entry.file.isEmpty() && QFileInfo::exists(path)) { // Android may have cleared it away.
            out.push_back(std::move(entry));
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.opened > b.opened; });
    return out;
}

kernel::Result<ModelShelf::Entry> ModelShelf::Add(const QString& source) {
    using Out = kernel::Result<Entry>;
    Entry entry;
    entry.id = QUuid::createUuid().toString(QUuid::Id128);
    // Another app may give a name with folders in it.
    entry.file = QString::fromStdString(package::WithEndingLast(QFileInfo(picked::NameOf(source)).fileName().toStdString()));
    entry.source = source;
    entry.opened = QDateTime::currentDateTimeUtc();
    if (entry.file.isEmpty() || entry.file == QLatin1String(".") || entry.file == QLatin1String("..")) {
        entry.file = QStringLiteral("model");
    }
    if (!CanLoad(ToPath(entry.file))) {
        return Out::Failure(QCoreApplication::translate("ModelShelf", "SPARK3D cannot open this kind of file: %1")
                                .arg(entry.file)
                                .toStdString());
    }
    const QString deep = FolderOf(entry.id) + QLatin1Char('/') + QLatin1String(kDeep);
    const QString path = deep + QLatin1Char('/') + entry.file;
    entry.path = ToPath(path);
    if (!QDir().mkpath(deep) || !Copy(source, path) || !WriteInfo(FolderOf(entry.id), entry)) {
        Remove(entry.id);
        return Out::Failure(
            QCoreApplication::translate("ModelShelf", "%1 could not be read. Check that it is on this phone and that there is space left.")
                .arg(entry.file)
                .toStdString());
    }
    int kept = 0;
    for (const auto& other : Entries()) {
        if (other.id != entry.id && (other.source == source || kept + 1 >= kMost)) {
            Remove(other.id);
        } else if (other.id != entry.id) {
            ++kept;
        }
    }
    return Out::Success(std::move(entry));
}

void ModelShelf::Touch(const Entry& entry) {
    Entry now = entry;
    now.opened = QDateTime::currentDateTimeUtc();
    WriteInfo(FolderOf(now.id), now);
}

void ModelShelf::Remove(const QString& id) {
    if (!id.isEmpty() && !id.contains(QLatin1Char('/')) && !id.contains(QLatin1Char('\\')) && !id.startsWith(QLatin1Char('.'))) {
        QDir(FolderOf(id)).removeRecursively();
    }
}

int ModelShelf::AddParts(const Entry& assembly, const std::vector<FoundFile>& candidates) {
    const fs::path root = ToPath(QDir::cleanPath(FolderOf(assembly.id)));
    int copied = 0;
    for (bool more = true; more;) {
        more = false; // A part that just came may need parts itself.
        for (const auto& wanted : MissingParts(assembly.path)) {
            const auto inside = wanted.lexically_relative(root);
            if (inside.empty() || *inside.begin() == ".." || !IsOwnFile(wanted)) {
                continue;
            }
            const QString name = ToText(wanted.filename());
            const FoundFile* best = nullptr;
            const auto look = [&](const auto& fits) {
                int most = -1;
                for (const auto& candidate : candidates) {
                    if (const int same = fits(candidate.name) ? FoldersInCommon(wanted, candidate.folders) : -1; same > most) {
                        most = same;
                        best = &candidate;
                    }
                }
            };
            look([&name](const QString& found) { return found.compare(name, Qt::CaseInsensitive) == 0; });
            if (!best) {
                look([&name](const QString& found) { return IsRenamed(name, found); });
            }
            if (best && QDir().mkpath(ToText(wanted.parent_path())) && Copy(best->address, ToText(wanted))) {
                ++copied;
                more = true;
            }
        }
    }
    return copied;
}

std::vector<FoundFile> ModelShelf::DocumentsIn(const QString& folder) {
    std::vector<FoundFile> out;
    Collect(folder, {}, out);
    return out;
}

} // namespace spark3d::ui::phone
