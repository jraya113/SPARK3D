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
#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kLock = "lock";
constexpr auto kDocument = ".spark3d"; // Nobody sees the names of these copies, and older ones have it.
constexpr auto kNote = ".json"; // Written last, so a copy without it is not complete.

QString NoteOf(const QString& document) {
    return document.chopped(static_cast<int>(qstrlen(kDocument))) + QLatin1String(kNote);
}

QString WriteCopy(const document::DocumentState& state, const QString& file, const QJsonObject& note) {
    const auto saved = document::SaveDocument(state, ToPath(file));
    if (!saved) {
        return QString::fromStdString(saved.error);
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

void RecoveryStore::Write(const QString& key, document::DocumentState state, const QString& name, const LastingPlace& original,
                          std::function<void(const QString&)> done, const RecoveredDocument& replaced) {
    if (!lock_) {
        const QString own = folder_ + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces);
        auto lock = std::make_unique<QLockFile>(own + QLatin1Char('/') + QLatin1String(kLock));
        lock->setStaleLockTime(0); // However long the program runs
        if (!QDir().mkpath(own) || !lock->tryLock()) {
            if (done) {
                done(QDir::toNativeSeparators(folder_));
            }
            return;
        }
        own_ = own;
        lock_ = std::move(lock);
    }
    const QJsonObject note{{QStringLiteral("name"), name},
                           {QStringLiteral("original"), original.file},
                           {QStringLiteral("inside"), original.inside},
                           {QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
    const QString file = own_ + QLatin1Char('/') + key + QLatin1String(kDocument);
    auto shared = std::make_shared<const document::DocumentState>(std::move(state));
    worker_.start([shared = std::move(shared), file, note, done = std::move(done), old = replaced.file]() {
        QString error;
        try {
            error = WriteCopy(*shared, file, note);
        } catch (const std::exception& e) {
            error = QString::fromLocal8Bit(e.what());
        }
        if (error.isEmpty() && !old.isEmpty()) {
            QFile::remove(NoteOf(old));
            QFile::remove(old);
        }
        if (done) {
            done(error);
        }
    });
}

void RecoveryStore::Forget(const QString& key) {
    if (!lock_) {
        return;
    }
    worker_.start([file = own_ + QLatin1Char('/') + key + QLatin1String(kDocument)]() {
        QFile::remove(NoteOf(file));
        QFile::remove(file);
    });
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
                           QDateTime::fromString(note.value(QStringLiteral("time")).toString(), Qt::ISODate).toLocalTime()});
            isEmpty = false;
        }
        if (isEmpty) {
            std::erase_if(claimed_, isHeld); // Unlocks it too
            QDir(path).removeRecursively();
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.time > b.time; });
    return out;
}

void RecoveryStore::Remove(const RecoveredDocument& left) {
    worker_.start([file = left.file]() {
        QFile::remove(NoteOf(file));
        QFile::remove(file);
    });
}

} // namespace spark3d::ui::desktop
