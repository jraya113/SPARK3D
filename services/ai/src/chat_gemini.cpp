// Google's Gemini API
#include "chat_provider.hpp"

namespace spark3d::services::ai {

namespace {

using json = nlohmann::json;

json AnswerOf(const ChatTurn& turn, const LlmConfig& config) {
    if (HasRaw(turn, config)) {
        return json::parse(turn.raw);
    }
    json parts = json::array();
    if (!turn.text.empty() || turn.calls.empty()) {
        parts.push_back({{"text", turn.text}});
    }
    for (const auto& call : turn.calls) {
        parts.push_back({{"functionCall", {{"name", call.name}, {"args", ArgumentsOf(call)}}}});
    }
    return parts;
}

json ResultsOf(const ChatTurn& turn) {
    json parts = json::array();
    for (const auto& result : turn.results) {
        parts.push_back({{"functionResponse", {{"name", result.name}, {"response", {{result.ok ? "result" : "error", result.text.empty() ? "Done" : result.text}}}}}});
    }
    for (const auto& result : turn.results) {
        if (!result.pngBase64.empty()) {
            parts.push_back({{"inlineData", {{"mimeType", "image/png"}, {"data", result.pngBase64}}}});
        }
    }
    return parts;
}

class GeminiReader final : public ChatReader {
public:
    GeminiReader(const LlmConfig& config, ChatEvents events) : model_(config.model), events_(std::move(events)) {}

private:
    void ReadEvent(const std::string& text) override {
        const json event = json::parse(text);
        if (event.contains("usageMetadata")) {
            reply_.inputTokens = event["usageMetadata"].value("promptTokenCount", 0LL);
            reply_.outputTokens = event["usageMetadata"].value("candidatesTokenCount", 0LL);
        }
        if (event.contains("promptFeedback") && event["promptFeedback"].contains("blockReason")) {
            stop_ = "SAFETY";
            isComplete_ = true;
        }
        if (!event.contains("candidates") || event["candidates"].empty()) {
            return;
        }
        const json& candidate = event["candidates"][0];
        for (const auto& part : candidate.value("content", json::object()).value("parts", json::array())) {
            Add(part);
        }
        if (candidate.contains("finishReason") && candidate["finishReason"].is_string()) {
            stop_ = candidate["finishReason"].get<std::string>();
            isComplete_ = true;
        }
    }

    void Add(const json& part) {
        parts_.push_back(part); // As it is: it can hold a signature that has to come back.
        if (part.contains("functionCall")) {
            const json& call = part["functionCall"];
            reply_.turn.calls.push_back({"call_" + std::to_string(reply_.turn.calls.size()), call.at("name").get<std::string>(), Written(call.value("args", json::object()))});
        } else if (part.contains("text") && !part.value("thought", false)) {
            const auto piece = part["text"].get<std::string>();
            reply_.turn.text += piece;
            if (events_.text && !piece.empty()) {
                events_.text(piece);
            }
        }
    }

    void Complete() override {
        reply_.turn.raw = parts_.empty() ? std::string() : Written(parts_);
        reply_.turn.rawModel = model_;
        if (stop_ == "STOP") {
            reply_.end = reply_.turn.calls.empty() ? ChatReply::End::Finished : ChatReply::End::WantsTools;
        } else if (stop_ == "MAX_TOKENS") {
            reply_.end = ChatReply::End::TooLong;
        } else if (stop_ == "MALFORMED_FUNCTION_CALL") {
            reply_.error = "The model wrote a command that cannot be read. Ask again";
            reply_.end = ChatReply::End::Failed;
        } else {
            reply_.end = ChatReply::End::Refused;
        }
    }

    std::string model_;
    ChatEvents events_;
    json parts_ = json::array();
    std::string stop_;
};

} // namespace

json GeminiBody(const LlmConfig& config, const ChatRequest& request) {
    json contents = json::array();
    for (const auto& turn : request.turns) {
        switch (turn.role) {
        case ChatTurn::Role::User:
            contents.push_back({{"role", "user"}, {"parts", json::array({{{"text", turn.text}}})}});
            break;
        case ChatTurn::Role::Assistant:
            contents.push_back({{"role", "model"}, {"parts", AnswerOf(turn, config)}});
            break;
        case ChatTurn::Role::Tools:
            contents.push_back({{"role", "user"}, {"parts", ResultsOf(turn)}});
            break;
        }
    }
    json body{{"contents", std::move(contents)}, {"systemInstruction", {{"parts", json::array({{{"text", request.system}}})}}}};
    if (!request.tools.empty()) {
        json functions = json::array();
        for (const auto& tool : request.tools) {
            functions.push_back({{"name", tool.name}, {"description", tool.description}, {"parametersJsonSchema", json::parse(tool.schemaJson)}});
        }
        body["tools"] = json::array({{{"functionDeclarations", std::move(functions)}}});
    }
    return body;
}

std::unique_ptr<ChatReader> MakeGeminiReader(const LlmConfig& config, ChatEvents events) {
    return std::make_unique<GeminiReader>(config, std::move(events));
}

} // namespace spark3d::services::ai
