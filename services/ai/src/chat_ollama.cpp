// Ollama on this computer or in the same network
#include "chat_provider.hpp"

namespace spark3d::services::ai {

namespace {

using json = nlohmann::json;

/// Ollama starts models with room for few words, too few for the tools of SPARK3D.
constexpr int kContext = 65536;

class OllamaReader final : public ChatReader {
public:
    explicit OllamaReader(ChatEvents events) : events_(std::move(events)) {}

private:
    void ReadEvent(const std::string& text) override {
        const json event = json::parse(text);
        const json message = event.value("message", json::object());
        if (message.contains("content") && message["content"].is_string()) {
            const auto piece = message["content"].get<std::string>();
            reply_.turn.text += piece;
            if (events_.text && !piece.empty()) {
                events_.text(piece);
            }
        }
        if (message.contains("tool_calls") && message["tool_calls"].is_array()) {
            for (const auto& call : message["tool_calls"]) {
                const json& function = call.at("function");
                const json arguments = function.value("arguments", json::object());
                reply_.turn.calls.push_back({"call_" + std::to_string(reply_.turn.calls.size()), function.at("name").get<std::string>(),
                                             arguments.is_string() ? arguments.get<std::string>() : Written(arguments)});
            }
        }
        if (event.value("done", false)) {
            stop_ = event.value("done_reason", "stop");
            reply_.inputTokens = event.value("prompt_eval_count", 0LL);
            reply_.outputTokens = event.value("eval_count", 0LL);
            isComplete_ = true;
        }
    }

    void Complete() override {
        reply_.end = stop_ == "length"           ? ChatReply::End::TooLong
                     : reply_.turn.calls.empty() ? ChatReply::End::Finished
                                                 : ChatReply::End::WantsTools;
    }

    ChatEvents events_;
    std::string stop_;
};

} // namespace

json OllamaBody(const LlmConfig& config, const ChatRequest& request) {
    json messages = json::array({{{"role", "system"}, {"content", request.system}}});
    for (const auto& turn : request.turns) {
        if (turn.role == ChatTurn::Role::Tools) {
            for (const auto& result : turn.results) {
                json message{{"role", "tool"}, {"tool_name", result.name}, {"content", result.ok ? result.text : "Error: " + result.text}};
                if (!result.pngBase64.empty()) {
                    message["images"] = json::array({result.pngBase64});
                }
                messages.push_back(std::move(message));
            }
            continue;
        }
        json message{{"role", turn.role == ChatTurn::Role::User ? "user" : "assistant"}, {"content", turn.text}};
        for (const auto& call : turn.calls) {
            message["tool_calls"].push_back({{"function", {{"name", call.name}, {"arguments", ArgumentsOf(call)}}}});
        }
        messages.push_back(std::move(message));
    }
    json body{{"model", config.model}, {"messages", std::move(messages)}, {"stream", true}, {"options", {{"num_ctx", kContext}}}};
    for (const auto& tool : request.tools) {
        body["tools"].push_back({{"type", "function"}, {"function", {{"name", tool.name}, {"description", tool.description}, {"parameters", json::parse(tool.schemaJson)}}}});
    }
    return body;
}

std::unique_ptr<ChatReader> MakeOllamaReader(const LlmConfig& /*config*/, ChatEvents events) {
    return std::make_unique<OllamaReader>(std::move(events));
}

} // namespace spark3d::services::ai
