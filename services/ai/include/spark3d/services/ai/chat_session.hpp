#pragma once

#include "spark3d/services/ai/chat_client.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::services::ai {

/// A conversation in which the model uses tools until it has done what it was asked. Everything runs in one
/// thread; the client and the tools answer later, through that thread.
class ChatSession {
public:
    /// Runs a tool and calls `done` later. It must call it also when the tool fails.
    using ToolRunner = std::function<void(const ChatToolCall& call, std::function<void(ChatToolResult)> done)>;

    enum class Outcome { Done, Stopped, Failed };

    struct Listener {
        ChatEvents events;
        std::function<void(const ChatToolCall& call)> toolStarted;
        std::function<void(const ChatToolCall& call, const ChatToolResult& result)> toolDone;
        /// `problem` is a sentence for the person when the outcome is Failed.
        std::function<void(Outcome outcome, const std::string& problem)> finished;
    };

    ChatSession(std::string system, std::vector<ChatTool> tools, ToolRunner run, Listener listener);
    ~ChatSession();
    ChatSession(const ChatSession&) = delete;
    ChatSession& operator=(const ChatSession&) = delete;

    /// Another model can take the conversation over. Not while it is busy.
    void SetClient(std::unique_ptr<IChatClient> client);

    /// Only when it is not busy.
    void Ask(const std::string& text);
    /// Ends the answer. A tool that is running finishes, but nobody waits for it.
    void Stop();
    [[nodiscard]] bool IsBusy() const { return isBusy_; }
    /// True when the last question failed before any answer, so that it is no longer part of the conversation.
    [[nodiscard]] bool IsQuestionDropped() const { return isDropped_; }
    [[nodiscard]] const std::vector<ChatTurn>& Turns() const { return request_.turns; }
    [[nodiscard]] long long InputTokens() const { return inputTokens_; }
    [[nodiscard]] long long OutputTokens() const { return outputTokens_; }

private:
    void NextRound();
    void Take(ChatReply reply);
    void RunNextTool();
    void Finish(Outcome outcome, const std::string& problem = {});
    /// Every call in the conversation needs an answer, or the provider refuses all that follows.
    void AnswerOpenCalls(const std::string& reason);

    ChatRequest request_;
    ToolRunner run_;
    Listener listener_;
    std::unique_ptr<IChatClient> client_;
    std::vector<ChatToolCall> open_; // Calls that still have no result
    std::shared_ptr<int> life_ = std::make_shared<int>(0); // Counts what was asked, so that late answers are left out
    long long inputTokens_ = 0;
    long long outputTokens_ = 0;
    int rounds_ = 0;
    bool isBusy_ = false;
    bool isDropped_ = false;
};

} // namespace spark3d::services::ai
