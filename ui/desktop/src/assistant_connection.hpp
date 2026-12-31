#pragma once

#include "assistant_job.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/services/mcp/mcp_server.hpp"
#include "spark3d/viewport/render_image.hpp"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QThread>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace spark3d::services::scripting {
struct ScriptOptions;
}

namespace spark3d::ui::desktop {

/// Lets AI assistants on this computer look at the open document and change it, through the Model
/// Context Protocol. The server waits for them in a thread of its own, and everything that
/// touches the document runs in the thread of this object.
class AssistantConnection final : public QObject {
    Q_OBJECT

public:
    /// `busy` returns why the document cannot be changed right now, or an empty text.
    AssistantConnection(document::ICommandSession& session, std::function<QString()> busy, QObject* parent);
    ~AssistantConnection() override;

    /// Runs an action in the thread of the document and waits for it. False when the connection ends.
    using Runner = std::function<bool(const std::function<void()>& action)>;
    /// What tools need that take several visits to the document.
    struct Host {
        Runner run;
        /// True when the person pressed Stop since the call of the tool began.
        std::function<bool()> isStopped;
        /// Runs a script on a copy of the document and takes the copy over as one step for undo with this name.
        std::function<services::mcp::ToolAnswer(const QString& script, const services::scripting::ScriptOptions& options, const std::string& name)> runScript;
        /// Takes over a changed copy of the document as one step for undo. `before` is what the document was when it was
        /// copied. Returns why it did not work, or nothing.
        std::function<QString(const document::ICommandSession& changed, std::uint64_t before, const std::string& name)> takeOver;
        /// To be called in the thread of the document, after a tool has changed it.
        std::function<void()> changed;
    };
    /// Adds the tools that need more than the document, each time that the connection starts.
    void SetMoreTools(std::function<std::vector<services::mcp::ExtraTool>(const Host& host)> make) { moreTools_ = std::move(make); }

    /// False when another program uses the port. Port 0 takes a free one.
    bool Start(int port);
    /// For the chat inside SPARK3D: the same tools without a port, so that no other program can use them.
    void StartInside();
    /// Only after StartInside(). Asks the server, in its own thread, and calls `done` in this one. `error` is empty
    /// when it worked.
    void Call(const QString& method, const QJsonObject& params, std::function<void(const QJsonObject& result, const QString& error)> done);
    /// What follows becomes one step for undo when EndJob() is called.
    void BeginJob(const QString& name);
    AssistantJob::Outcome EndJob();
    void Stop();
    [[nodiscard]] bool IsRunning() const { return thread_ != nullptr; }
    [[nodiscard]] int Port() const { return port_; }
    /// With this, assistants can look at the document but not change it.
    void SetReadOnly(bool on) { readOnly_ = on; }

    /// Ends what an assistant is doing, and refuses its changes until Continue. It can still look. What it did in
    /// the job that is open becomes one step for undo.
    void Pause();
    void Continue();
    [[nodiscard]] bool IsPaused() const { return paused_; }
    /// What an assistant is told when the person pressed Stop.
    [[nodiscard]] static QString PausedReason();

signals:
    /// The connection was turned on or off, paused or continued.
    void StateChanged();
    /// A program connected. It chose the name itself, so show it as plain text only.
    void ProgramNamed(const QString& name);
    void ToolStarted(const QString& tool);
    /// An assistant used a tool. `error` says why it failed, and is empty otherwise.
    void ToolUsed(const QString& tool, const QString& error);
    void DocumentChanged();
    /// The steps of a job became one. The document with the content `after` is the same as with `before`.
    void StepsJoined(std::uint64_t before, std::uint64_t after);

private:
    /// Runs `action` in the thread of this object and waits for it. False when Stop came first.
    bool OnDocumentThread(const std::function<void()>& action);
#ifdef SPARK3D_HAS_MCP_BRIDGE
    void TellBridge();
#endif
    void MakeServer();
    void AddTools(services::mcp::McpServer& server);
    /// Stop() without the signal, for a start that failed or comes next.
    void End();
    [[nodiscard]] bool IsCallStopped() const { return pauses_ != pausesAtCall_; }
    [[nodiscard]] services::mcp::ToolAnswer DrawPicture(const std::string& arguments);
    [[nodiscard]] services::mcp::ToolAnswer RunScript(const QString& script, const services::scripting::ScriptOptions& options, const std::string& name);
    [[nodiscard]] services::mcp::ToolAnswer FindFeatures(const std::string& arguments);
    void AddJobTools(services::mcp::McpServer& server);
    /// After a change of an assistant, in the thread of the document.
    void TellChange();
    /// Takes over a copy that was changed since the document had the content `before`, as one step.
    /// Returns why not, or an empty text.
    [[nodiscard]] QString TakeOver(const document::ICommandSession& changed, std::uint64_t before, const std::string& name);

    document::ICommandSession& session_;
    AssistantJob job_;
    std::function<QString()> busy_;
    std::function<std::vector<services::mcp::ExtraTool>(const Host&)> moreTools_;
    std::unique_ptr<services::mcp::McpServer> server_;
    std::unique_ptr<QThread> thread_;
    QObject* inside_ = nullptr; // Lives in that thread after StartInside(), which then waits for calls and not for a port.
    std::unique_ptr<viewport::PicturePainter> painter_; // Made for the first picture
    std::atomic<bool> stop_ = false;
    std::atomic<bool> readOnly_ = false;
    std::atomic<bool> paused_ = false;
    std::atomic<int> pauses_ = 0;       // Counted, so that Stop also counts when Continue follows at once
    std::atomic<int> pausesAtCall_ = 0; // The server carries out one call at a time.
    int port_ = 0;
};

} // namespace spark3d::ui::desktop
