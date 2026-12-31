// The Chat Completions API of OpenAI, llama.cpp and many other services
#include "chat_provider.hpp"

#include <map>

namespace spark3d::services::ai {

namespace {

using json = nlohmann::json;

json AnswerOf(const ChatTurn& turn) {
    json message{{"role", "assistant"}, {"content", turn.text}};
    if (!turn.calls.empty()) {
        json calls = json::array();
        for (const auto& call : turn.calls) {
            calls.push_back({{"id", call.id}, {"type", "function"}, {"function", {{"name", call.name}, {"arguments", Written(ArgumentsOf(call))}}}});
        }
        message["tool_calls"] = std::move(calls);
    }
    return message;
}

/// Answers of tools hold text only, so their pictures follow in a message of their own.
void AddResults(json& messages, const ChatTurn& turn) {
    json pictures = json::array();
    for (const auto& result : turn.results) {
        std::string text = result.ok ? result.text : "Error: " + result.text;
        if (!result.pngBase64.empty()) {
            text += "(The picture follows.)";
            pictures.push_back({{"type", "image_url"}, {"image_url", {{"url", "data:image/png;base64," + result.pngBase64}}}});
        }
        messages.push_back({{"role", "tool"}, {"tool_call_id", result.callId}, {"content", text.empty() ? "Done" : text}});
    }
    if (!pictures.empty()) {
        // Bare braces would add two lists in place of one object.
        pictures.insert(pictures.begin(), json::object({{"type", "text"}, {"text", "The pictures that the tools have made:"}}));
        messages.push_back({{"role", "user"}, {"content", std::move(pictures)}});
    }
}

class OpenAiReader final : public ChatReader {
public:
    explicit OpenAiReader(ChatEvents events) : events_(std::move(events)) {}

private:
    void ReadEvent(const std::string& text) override {
        const json event = json::parse(text);
        if (event.contains("usage") && event["usage"].is_object()) {
            reply_.inputTokens = event["usage"].value("prompt_tokens", 0LL);
            reply_.outputTokens = event["usage"].value("completion_tokens", 0LL);
        }
        if (!event.contains("choices") || event["choices"].empty()) {
            return;
        }
        const json& choice = event["choices"][0];
        const json delta = choice.value("delta", json::object());
        if (delta.contains("content") && delta["content"].is_string()) {
            const auto piece = delta["content"].get<std::string>();
            reply_.turn.text += piece;
            if (events_.text && !piece.empty()) {
                events_.text(piece);
            }
        }
        if (delta.contains("tool_calls") && delta["tool_calls"].is_array()) {
            for (const auto& call : delta["tool_calls"]) {
                AddCall(call);
            }
        }
        if (choice.contains("finish_reason") && choice["finish_reason"].is_string()) {
            stop_ = choice["finish_reason"].get<std::string>();
            isComplete_ = true;
        }
    }

    void AddCall(const json& piece) {
        auto& call = calls_[piece.value("index", 0)];
        if (piece.contains("id") && piece["id"].is_string()) {
            call.id = piece["id"].get<std::string>();
        }
        const json function = piece.value("function", json::object());
        if (function.contains("name") && function["name"].is_string()) {
            call.name += function["name"].get<std::string>();
        }
        if (function.contains("arguments") && function["arguments"].is_string()) {
            call.arguments += function["arguments"].get<std::string>();
        }
    }

    void Complete() override {
        for (auto& [index, call] : calls_) {
            if (call.id.empty()) {
                call.id = "call_" + std::to_string(index);
            }
            if (call.arguments.empty()) {
                call.arguments = "{}";
            }
            reply_.turn.calls.push_back(std::move(call));
        }
        reply_.end = stop_ == "length"           ? ChatReply::End::TooLong
                     : stop_ == "content_filter" ? ChatReply::End::Refused
                     : reply_.turn.calls.empty() ? ChatReply::End::Finished
                                                 : ChatReply::End::WantsTools;
    }

    ChatEvents events_;
    std::map<int, ChatToolCall> calls_;
    std::string stop_;
};

} // namespace

json OpenAiBody(const LlmConfig& config, const ChatRequest& request) {
    json messages = json::array({{{"role", "system"}, {"content", request.system}}});
    for (const auto& turn : request.turns) {
        switch (turn.role) {
        case ChatTurn::Role::User:
            messages.push_back({{"role", "user"}, {"content", turn.text}});
            break;
        case ChatTurn::Role::Assistant:
            messages.push_back(AnswerOf(turn));
            break;
        case ChatTurn::Role::Tools:
            AddResults(messages, turn);
            break;
        }
    }
    json body{{"messages", std::move(messages)}, {"stream", true}, {"stream_options", {{"include_usage", true}}}};
    if (!config.model.empty()) {
        body["model"] = config.model;
    }
    if (!request.tools.empty()) {
        json tools = json::array();
        for (const auto& tool : request.tools) {
            tools.push_back({{"type", "function"}, {"function", {{"name", tool.name}, {"description", tool.description}, {"parameters", json::parse(tool.schemaJson)}}}});
        }
        body["tools"] = std::move(tools);
    }
    return body;
}

std::unique_ptr<ChatReader> MakeOpenAiReader(const LlmConfig& /*config*/, ChatEvents events) {
    return std::make_unique<OpenAiReader>(std::move(events));
}

} // namespace spark3d::services::ai
