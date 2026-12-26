#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/services/mcp/mcp_server.hpp"
#include "spark3d/viewport/render_image.hpp"

#include <QObject>
#include <QString>
#include <QThread>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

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
    /// Adds the tools that need more than the document, each time that the connection starts.
    void SetMoreTools(std::function<std::vector<services::mcp::ExtraTool>(const Runner& run)> make) { moreTools_ = std::move(make); }

    /// False when another program uses the port. Port 0 takes a free one.
    bool Start(int port);
    void Stop();
    [[nodiscard]] bool IsRunning() const { return thread_ != nullptr; }
    [[nodiscard]] int Port() const { return port_; }
    /// With this, assistants can look at the document but not change it.
    void SetReadOnly(bool on) { readOnly_ = on; }

signals:
    /// An assistant used a tool. `error` says why it failed, and is empty otherwise.
    void ToolUsed(const QString& tool, const QString& error);
    void DocumentChanged();

private:
    /// Runs `action` in the thread of this object and waits for it. False when Stop came first.
    bool OnDocumentThread(const std::function<void()>& action);
#ifdef SPARK3D_HAS_MCP_BRIDGE
    void TellBridge();
#endif
    void AddTools(services::mcp::McpServer& server);
    [[nodiscard]] services::mcp::ToolAnswer DrawPicture(const std::string& arguments);
    [[nodiscard]] services::mcp::ToolAnswer RunScript(const std::string& arguments);
    [[nodiscard]] services::mcp::ToolAnswer FindFeatures(const std::string& arguments);
    /// Takes over a copy that was changed since the document had the content `before`, as one step.
    /// Returns why not, or an empty text.
    [[nodiscard]] QString TakeOver(const document::ICommandSession& changed, std::uint64_t before, const std::string& name);

    document::ICommandSession& session_;
    std::function<QString()> busy_;
    std::function<std::vector<services::mcp::ExtraTool>(const Runner&)> moreTools_;
    std::unique_ptr<services::mcp::McpServer> server_;
    std::unique_ptr<QThread> thread_;
    std::unique_ptr<viewport::PicturePainter> painter_; // Made for the first picture
    std::atomic<bool> stop_ = false;
    std::atomic<bool> readOnly_ = false;
    int port_ = 0;
};

} // namespace spark3d::ui::desktop
