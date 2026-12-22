#pragma once

#include "spark3d/document/command_session.hpp"

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <mutex>

class QJSEngine;

namespace spark3d::services::scripting {

struct ScriptResult {
    bool ok = false;
    bool stopped = false;
    QString error;
    int line = 0; // Where the error is, counted from 1. 0 when unknown
};

/// Runs scripts in JavaScript that build and change a part. A script reaches nothing but the
/// document: no files, no network and no other programs. Run and Stop may be called from
/// different threads.
class ScriptRunner {
public:
    using Print = std::function<void(const QString&)>;

    /// Runs the script on `session`. Pass a copy of the document and take it over with
    /// ICommandSession::Adopt, so that a script is one undo step and a failed one changes nothing.
    ScriptResult Run(const QString& script, document::ICommandSession& session, const Print& print);

    /// Ends the script that is running. A command of the model that has begun is finished first.
    void Stop();

    /// Words that scripts can use, for an editor.
    [[nodiscard]] static QStringList Keywords();
    [[nodiscard]] static QStringList ModelFunctions();

private:
    std::mutex mutex_;
    QJSEngine* running_ = nullptr;
    std::atomic<bool> stopped_ = false;
};

} // namespace spark3d::services::scripting
