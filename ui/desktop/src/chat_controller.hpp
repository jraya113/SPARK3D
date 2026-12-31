#pragma once

#include "assistant_job.hpp"
#include "spark3d/services/ai/chat_session.hpp"

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class QDockWidget;
class QJsonObject;

namespace spark3d::services::cloud {
class ISecretStore;
}

namespace spark3d::ui::desktop {

class AssistantConnection;
class ChatPanel;
class ChatSettings;
class DesktopWorkspace;

/// AI Chat: the user says what to build, and a model builds it with the tools that AI programs have too. What it
/// changes for one question is one step for undo.
class ChatController final : public QObject {
    Q_OBJECT

public:
    explicit ChatController(DesktopWorkspace& workspace);
    ~ChatController() override;
    [[nodiscard]] static ChatController* Of(const DesktopWorkspace& workspace);

    /// Opens the panel, also when the workspace itself is hidden behind Tablet mode.
    void Show();
    void Ask(const QString& text);
    void Stop();
    void StartAgain();
    [[nodiscard]] bool IsBusy() const { return isBusy_; }
    [[nodiscard]] ChatPanel& Panel() const { return *panel_; }
    [[nodiscard]] ChatSettings& Choices() const { return *settings_; }

    /// For tests: another model, and another place for keys.
    using ClientMaker = std::function<std::unique_ptr<services::ai::IChatClient>(const services::ai::LlmConfig& config)>;
    void SetClientMaker(ClientMaker make) { makeClient_ = std::move(make); }
    void SetStore(std::unique_ptr<services::cloud::ISecretStore> store);

private:
    void BuildDock();
    void KeepPlace();
    /// Asks for the instructions and tools, once per conversation, and then for the answer.
    void Prepare(std::function<void()> ready);
    void MakeSession(const QJsonObject& hello, const QJsonObject& list);
    [[nodiscard]] services::ai::ChatSession::Listener Listener();
    void RunTool(const services::ai::ChatToolCall& call, std::function<void(services::ai::ChatToolResult)> done);
    void Finish(services::ai::ChatSession::Outcome outcome, const QString& problem);
    void OnSettings();
    void OnUndo();
    void ShowModel();
    void ShowSelection();
    /// The question with what the model cannot see: the document and the selection
    [[nodiscard]] QString WithContext(const QString& text) const;

    DesktopWorkspace& workspace_;
    std::unique_ptr<ChatSettings> settings_;
    ClientMaker makeClient_;
    QDockWidget* dock_ = nullptr;
    ChatPanel* panel_ = nullptr;
    AssistantConnection* connection_ = nullptr; // Made for the first question
    std::unique_ptr<services::ai::ChatSession> session_;
    QString asked_;
    std::uint64_t before_ = 0; // Contents of the document when the question came, and after the answer
    std::uint64_t after_ = 0;
    std::optional<AssistantJob::Outcome> stoppedJob_; // How the job of an answer ended that was stopped
    int conversation_ = 0; // Counted, so that a late list of tools is left out
    bool isBusy_ = false;
};

} // namespace spark3d::ui::desktop
