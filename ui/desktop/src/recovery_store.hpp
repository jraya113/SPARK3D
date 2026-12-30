#pragma once

#include "picked_file.hpp"
#include "spark3d/document/document_state.hpp"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QThreadPool>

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
    /// an empty text. `key` tells the open documents apart. The new copy takes the place of `replaced`.
    void Write(const QString& key, document::DocumentState state, const QString& name, const LastingPlace& original,
               std::function<void(const QString& error)> done = {}, const RecoveredDocument& replaced = {});
    /// The document was saved or given up. Also takes back a copy that is still being written.
    void Forget(const QString& key);
    /// Until everything asked for so far is done.
    void Wait() { worker_.waitForDone(); }

    /// What other sessions left, the newest first. No other program offers these while this one runs.
    [[nodiscard]] QList<RecoveredDocument> Left();
    /// After everything that is still being written.
    void Remove(const RecoveredDocument& left);

    /// The folder for the person who uses this computer.
    [[nodiscard]] static QString UsualFolder();

private:
    QString folder_;
    QString own_; // Below `folder_`, made with the first copy
    std::unique_ptr<QLockFile> lock_;
    std::vector<std::unique_ptr<QLockFile>> claimed_;
    QThreadPool worker_; // One thread, so that everything happens in order
};

} // namespace spark3d::ui::desktop
