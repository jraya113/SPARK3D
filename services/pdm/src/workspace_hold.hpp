#pragma once

#include "spark3d/services/pdm/workspace.hpp"
#include "workspace_files.hpp"

#include <QLockFile>
#include <QString>

namespace spark3d::services::pdm {

/// Keeps other programs from changing the files of a workspace for as long as it exists.
class Workspace::Hold {
public:
    static constexpr const char* kLockFile = ".spark3d-pdm.lock";

    /// Throws VaultError when another program does not finish soon.
    explicit Hold(Workspace& workspace) : files_(workspace), lock_(LockOf(workspace)) {
        if (!Try(kWaitForOthers)) {
            throw VaultError(lock_.error() == QLockFile::LockFailedError
                                 ? "Another program is working with the files in " + files::Utf8(workspace.root_) + ". Try again when it has finished."
                                 : "The folder " + files::Utf8(workspace.root_) + " cannot be written.");
        }
    }
    /// Holds nothing when another program is at work.
    struct IfFree {};
    Hold(Workspace& workspace, IfFree) : files_(workspace), lock_(LockOf(workspace)) { static_cast<void>(Try(0)); }
    ~Hold() {
        if (holds_) {
            --files_.held_;
        }
    }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return holds_; }

private:
    static constexpr int kWaitForOthers = 5000; // Milliseconds

    static QString LockOf(const Workspace& workspace) { return files::Name(workspace.root_ / kLockFile); }

    bool Try(int wait) {
        if (files_.held_ == 0) {
            lock_.setStaleLockTime(0); // A long download is no crash. Qt still sees when the other program is gone.
            if (!lock_.tryLock(wait)) {
                return false;
            }
            files_.Load();
        }
        ++files_.held_;
        holds_ = true;
        return true;
    }

    Workspace& files_;
    QLockFile lock_;
    bool holds_ = false;
};

} // namespace spark3d::services::pdm
