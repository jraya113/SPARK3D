#pragma once

#include "plugin_work.hpp"
#include "spark3d/document/command_session.hpp"

#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class QThread;

namespace spark3d::ui::desktop {

/// Lets a command of a plugin work on a copy of the document, in a thread of its own, so that the window stays usable.
/// The document itself never changes here.
class PluginRun final : public QObject {
    Q_OBJECT

public:
    /// Each run gets a new work.
    using Maker = std::function<std::unique_ptr<PluginWork>()>;
    PluginRun(const document::ICommandSession& session, Maker makeWork, QObject* parent = nullptr);
    ~PluginRun() override;

    /// Works with these answers, a JSON object. A run with others is stopped first.
    void Start(const QString& answers);
    void Stop();
    [[nodiscard]] bool IsRunning() const { return thread_ != nullptr; }
    /// Whether the last run has ended by itself, and was made with these answers for the document as it is now.
    [[nodiscard]] bool IsDone(const QString& answers) const;

    /// Of the last run, once it has ended
    [[nodiscard]] const services::scripting::ScriptResult& Result() const { return job_->result; }
    [[nodiscard]] const document::ICommandSession& Copy() const { return *job_->copy; }
    [[nodiscard]] bool HasChanges() const { return job_->copy->ContentId() != job_->start; }
    [[nodiscard]] const PluginWork& Work() const { return *job_->work; }
    /// The last lines that it printed
    [[nodiscard]] const QString& Printed() const { return job_->printed; }

signals:
    /// A run has ended and no other one waits.
    void Finished();

private:
    struct Job {
        std::unique_ptr<PluginWork> work;
        std::unique_ptr<document::ICommandSession> copy;
        std::uint64_t start = 0; // The content before
        QString answers;
        QString printed;
        services::scripting::ScriptResult result;
    };
    void Launch(const QString& answers);
    void End();

    const document::ICommandSession& session_;
    Maker makeWork_;
    std::unique_ptr<Job> job_;
    std::unique_ptr<QThread> thread_;
    std::optional<QString> next_; // The answers to run with when this run has ended
    QTimer stopping_;
};

} // namespace spark3d::ui::desktop
