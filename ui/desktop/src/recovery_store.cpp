#include "recovery_store.hpp"

#include "file_path.hpp"
#include "spark3d/document/document_file.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kLock = "lock";
constexpr auto kDocument = ".spark3d"; // Nobody sees the names of these copies, and older ones have it.
constexpr auto kNote = ".json"; // Written last, so a copy without it is not complete.
constexpr auto kPicture = ".png";
constexpr auto kPostponed = ".later"; // An empty file
constexpr QSize kPictureSize(192, 144);
constexpr auto kCurrentFor = std::chrono::minutes(5); // `content` does not know every detail of a document.

QString Beside(const QString& document, const char* ending) {
    return document.chopped(static_cast<int>(qstrlen(kDocument))) + QLatin1String(ending);
}

QString NoteOf(const QString& document) { return Beside(document, kNote); }

/// The note first, because a copy without it is not offered.
void RemoveCopy(const QString& document) {
    for (const char* ending : {kNote, kPicture, kPostponed, kDocument}) {
        QFile::remove(Beside(document, ending));
    }
}

qint64 SizeOf(const RecoveredDocument& left) { return QFileInfo(left.file).size(); }

QString WriteCopy(const document::DocumentState& state, const QImage& picture, const QString& file, const QJsonObject& note) {
    const auto saved = document::SaveDocument(state, ToPath(file));
    if (!saved) {
        return QString::fromStdString(saved.error);
    }
    if (!picture.isNull()) { // The copy is good without it too.
        picture.scaled(kPictureSize, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(Beside(file, kPicture));
    }
    QSaveFile out(NoteOf(file));
    const QByteArray text = QJsonDocument(note).toJson(QJsonDocument::Compact);
    return out.open(QIODevice::WriteOnly) && out.write(text) == text.size() && out.commit() ? QString() : out.errorString();
}

} // namespace

RecoveryStore::RecoveryStore(QString folder)
    : folder_(std::move(folder)) {
    worker_.setMaxThreadCount(1);
}

RecoveryStore::~RecoveryStore() {
    worker_.waitForDone();
    if (lock_) {
        lock_->unlock();
        QDir(own_).removeRecursively();
    }
    for (const auto& lock : claimed_) {
        lock->unlock();
    }
}

QString RecoveryStore::UsualFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/recovery");
}

bool RecoveryStore::TakeFolder() {
    if (lock_) {
        return true;
    }
    const QString own = folder_ + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto lock = std::make_unique<QLockFile>(own + QLatin1Char('/') + QLatin1String(kLock));
    lock->setStaleLockTime(0); // However long the program runs
    if (!QDir().mkpath(own) || !lock->tryLock()) {
        return false;
    }
    own_ = own;
    lock_ = std::move(lock);
    return true;
}

void RecoveryStore::Write(UnsavedDocument unsaved, std::function<void(const QString&)> done, const RecoveredDocument& replaced) {
    if (!TakeFolder()) {
        if (done) {
            done(QDir::toNativeSeparators(folder_));
        }
        return;
    }
    const QJsonObject note{{QStringLiteral("name"), unsaved.name},
                           {QStringLiteral("original"), unsaved.original.file},
                           {QStringLiteral("inside"), unsaved.original.inside},
                           {QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
    const QString file = own_ + QLatin1Char('/') + unsaved.key + QLatin1String(kDocument);
    auto failed = std::make_shared<std::atomic<bool>>(false);
    auto& written = written_[unsaved.key];
    written.content = unsaved.content;
    written.age.start();
    written.failed = failed;
    auto shared = std::make_shared<const UnsavedDocument>(std::move(unsaved));
    worker_.start([shared = std::move(shared), file, note, failed, done = std::move(done), old = replaced.file]() {
        QString error;
        try {
            error = WriteCopy(shared->state, shared->picture, file, note);
        } catch (const std::exception& e) {
            error = QString::fromLocal8Bit(e.what());
        }
        *failed = !error.isEmpty();
        if (error.isEmpty() && !old.isEmpty()) {
            RemoveCopy(old);
        }
        if (done) {
            done(error);
        }
    });
}

bool RecoveryStore::IsCurrent(const QString& key, const QString& content) const {
    const auto found = written_.constFind(key);
    return found != written_.constEnd() && found->content == content && !*found->failed &&
           !found->age.hasExpired(std::chrono::milliseconds(kCurrentFor).count());
}

void RecoveryStore::Forget(const QString& key) {
    if (!lock_) {
        return;
    }
    written_.remove(key);
    worker_.start([file = own_ + QLatin1Char('/') + key + QLatin1String(kDocument)]() { RemoveCopy(file); });
}

QList<RecoveredDocument> RecoveryStore::Left() {
    QList<RecoveredDocument> out;
    for (const QFileInfo& session : QDir(folder_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString path = session.absoluteFilePath();
        if (lock_ && QFileInfo(own_) == session) {
            continue;
        }
        const auto isHeld = [&](const auto& lock) { return QFileInfo(lock->fileName()).absolutePath() == path; };
        if (std::none_of(claimed_.begin(), claimed_.end(), isHeld)) {
            auto lock = std::make_unique<QLockFile>(path + QLatin1Char('/') + QLatin1String(kLock));
            lock->setStaleLockTime(0);
            if (!lock->tryLock(0)) {
                continue; // That program is still running.
            }
            claimed_.push_back(std::move(lock));
        }
        bool isEmpty = true;
        for (const QFileInfo& copy : QDir(path).entryInfoList({QLatin1Char('*') + QLatin1String(kDocument)}, QDir::Files)) {
            QFile file(NoteOf(copy.absoluteFilePath()));
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            const auto note = QJsonDocument::fromJson(file.readAll()).object();
            const QString name = note.value(QStringLiteral("name")).toString();
            out.push_back({copy.absoluteFilePath(), name.isEmpty() ? copy.completeBaseName() : name,
                           {note.value(QStringLiteral("original")).toString(), note.value(QStringLiteral("inside")).toString()},
                           QDateTime::fromString(note.value(QStringLiteral("time")).toString(), Qt::ISODate).toLocalTime(),
                           QFile::exists(Beside(copy.absoluteFilePath(), kPicture)) ? Beside(copy.absoluteFilePath(), kPicture) : QString()});
            isEmpty = false;
        }
        if (isEmpty) {
            std::erase_if(claimed_, isHeld); // Unlocks it too
            QDir(path).removeRecursively();
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.time > b.time; });
    DropPostponed(out);
    return out;
}

void RecoveryStore::DropPostponed(QList<RecoveredDocument>& left) const {
    const QDateTime oldest = QDateTime::currentDateTime().addDays(-kKeptDays);
    qint64 bytes = 0;
    left.removeIf([&](const RecoveredDocument& each) { // The newest come first.
        bytes += SizeOf(each);
        if (!QFile::exists(Beside(each.file, kPostponed)) || (each.time >= oldest && bytes <= kMostBytes)) {
            return false;
        }
        bytes -= SizeOf(each);
        RemoveCopy(each.file);
        return true;
    });
}

void RecoveryStore::Postpone(const RecoveredDocument& left) {
    QFile mark(Beside(left.file, kPostponed));
    if (!mark.open(QIODevice::WriteOnly)) {
        qWarning("Could not mark a recovered document as postponed");
    }
}

void RecoveryStore::Remove(const RecoveredDocument& left) {
    worker_.start([file = left.file]() { RemoveCopy(file); });
}

} // namespace spark3d::ui::desktop
