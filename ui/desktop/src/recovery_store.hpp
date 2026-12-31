#pragma once

#include "picked_file.hpp"
#include "spark3d/document/document_state.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QLockFile;

namespace spark3d::ui::desktop {

/// A document that was open with unsaved changes when the program ended without closing it.
struct RecoveredDocument {
    QString file;     // The copy in the recovery folder
    QString name;
    LastingPlace original; // Where the document was saved before. Empty when it never was
    QDateTime time;   // Of the copy
    QString picture;  // A file with a small picture. Empty when there is none
};

/// An open document with unsaved changes.
struct UnsavedDocument {
    QString key; // Tells the open documents apart
    document::DocumentState state;
    QString name;
    LastingPlace original;
    QImage picture; // Of any size. May be empty
    QString content; // Stands for what is in it, for IsCurrent
};

/// Keeps copies of unsaved documents in a folder of its own, never beside the documents. The copies
/// go away when the program closes. Those that are still there were left by a crash.
class RecoveryStore {
public:
    /// Several running programs can share `folder`.
    explicit RecoveryStore(QString folder);
    ~RecoveryStore();
    RecoveryStore(const RecoveryStore&) = delete;
    RecoveryStore& operator=(const RecoveryStore&) = delete;

    /// Writes the copy of an open document on another thread. `done` runs there with an error, or with
    /// an empty text. The new copy takes the place of `replaced`.
    void Write(UnsavedDocument unsaved, std::function<void(const QString& error)> done = {}, const RecoveredDocument& replaced = {});
    /// Whether there is a copy with this `content` that is only a few minutes old.
    [[nodiscard]] bool IsCurrent(const QString& key, const QString& content) const;
    [[nodiscard]] bool IsBusy() const { return worker_.activeThreadCount() > 0; }
    /// The document was saved or given up. Also takes back a copy that is still being written.
    void Forget(const QString& key);
    /// Until everything asked for so far is done.
    void Wait() { worker_.waitForDone(); }

    /// What other sessions left, the newest first. No other program offers these while this one runs.
    [[nodiscard]] QList<RecoveredDocument> Left();
    /// After everything that is still being written.
    void Remove(const RecoveredDocument& left);
    /// The user saw it and wants to decide later. Such copies go after `kKeptDays`, or when all of them
    /// together need more than `kMostBytes`, the oldest first. A copy that was never offered stays.
    void Postpone(const RecoveredDocument& left);

    static constexpr int kKeptDays = 30;
    static constexpr qint64 kMostBytes = qint64{2} * 1024 * 1024 * 1024;

    /// The folder for the person who uses this computer.
    [[nodiscard]] static QString UsualFolder();

private:
    struct Written {
        QString content;
        QElapsedTimer age;
        std::shared_ptr<std::atomic<bool>> failed;
    };

    [[nodiscard]] bool TakeFolder();
    void DropPostponed(QList<RecoveredDocument>& left) const;

    QString folder_;
    QString own_; // Below `folder_`, made with the first copy
    std::unique_ptr<QLockFile> lock_;
    std::vector<std::unique_ptr<QLockFile>> claimed_;
    QHash<QString, Written> written_; // By key
    QThreadPool worker_; // One thread, so that everything happens in order
};

} // namespace spark3d::ui::desktop
