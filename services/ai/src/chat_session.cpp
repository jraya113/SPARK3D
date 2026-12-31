#include "spark3d/services/ai/chat_session.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::services::ai {

namespace {

constexpr int kMostRounds = 80; // Then the person decides whether it goes on.

} // namespace

ChatSession::ChatSession(std::string system, std::vector<ChatTool> tools, ToolRunner run, Listener listener)
    : run_(std::move(run)), listener_(std::move(listener)) {
    // Always in the same order, so that the provider can use again what it has read before.
    std::sort(tools.begin(), tools.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    request_.system = std::move(system);
    request_.tools = std::move(tools);
}

ChatSession::~ChatSession() {
    ++*life_;
}

void ChatSession::SetClient(std::unique_ptr<IChatClient> client) {
    client_ = std::move(client);
}

void ChatSession::Ask(const std::string& text) {
    request_.turns.push_back({ChatTurn::Role::User, text, {}, {}, {}, {}});
    isBusy_ = true;
    isDropped_ = false;
    rounds_ = 0;
    ++*life_;
    NextRound();
}

void ChatSession::NextRound() {
    if (++rounds_ > kMostRounds) {
        Finish(Outcome::Failed, "This took " + std::to_string(kMostRounds) + " steps so far. Write \"Go on\" to let it continue");
        return;
    }
    client_->Send(request_, listener_.events, [this, life = life_, asked = *life_](ChatReply reply) {
        if (*life == asked) {
            Take(std::move(reply));
        }
    });
}

void ChatSession::Take(ChatReply reply) {
    using End = ChatReply::End;
    inputTokens_ += reply.inputTokens;
    outputTokens_ += reply.outputTokens;
    if (reply.end == End::Failed || reply.end == End::Refused) {
        // What was never answered must not be read twice when the person asks again.
        if (request_.turns.back().role == ChatTurn::Role::User) {
            request_.turns.pop_back();
            isDropped_ = true;
        }
        Finish(Outcome::Failed, reply.end == End::Refused ? "The model declined this request. Try other words" : reply.error);
        return;
    }
    open_ = reply.turn.calls;
    request_.turns.push_back(std::move(reply.turn));
    if (reply.end == End::Paused) {
        NextRound();
        return;
    }
    if (!open_.empty()) {
        request_.turns.push_back({ChatTurn::Role::Tools, {}, {}, {}, {}, {}});
        if (reply.end == End::TooLong) {
            AnswerOpenCalls("Not run, because your message was cut off. Send it in smaller pieces");
            NextRound();
        } else {
            RunNextTool();
        }
        return;
    }
    Finish(reply.end == End::TooLong ? Outcome::Failed : Outcome::Done, reply.end == End::TooLong ? "The answer was too long and was cut off" : "");
}

void ChatSession::RunNextTool() {
    const ChatToolCall call = open_.front();
    if (listener_.toolStarted) {
        listener_.toolStarted(call);
    }
    run_(call, [this, life = life_, asked = *life_, call](ChatToolResult result) {
        if (*life != asked) {
            return;
        }
        result.callId = call.id;
        result.name = call.name;
        if (listener_.toolDone) {
            listener_.toolDone(call, result);
        }
        request_.turns.back().results.push_back(std::move(result));
        open_.erase(open_.begin());
        if (open_.empty()) {
            NextRound();
        } else {
            RunNextTool();
        }
    });
}

void ChatSession::AnswerOpenCalls(const std::string& reason) {
    for (const auto& call : std::exchange(open_, {})) {
        request_.turns.back().results.push_back({call.id, call.name, reason, {}, false});
    }
}

void ChatSession::Stop() {
    if (!isBusy_) {
        return;
    }
    ++*life_;
    client_->Cancel();
    AnswerOpenCalls("The person pressed Stop. Ask what they want before you try this again");
    Finish(Outcome::Stopped);
}

void ChatSession::Finish(Outcome outcome, const std::string& problem) {
    isBusy_ = false;
    if (listener_.finished) {
        listener_.finished(outcome, problem);
    }
}

} // namespace spark3d::services::ai
