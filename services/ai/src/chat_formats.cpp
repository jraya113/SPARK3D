#include "chat_provider.hpp"

#include <QByteArray>

#include <algorithm>

namespace spark3d::services::ai {

namespace {

using json = nlohmann::json;

constexpr std::string_view kData = "data:";

/// The address of the service without the path of the chat, for a list of its models.
std::string Root(const LlmConfig& config, std::string_view path) {
    std::string url = config.endpointUrl.empty() ? HttpLlmClient::ResolveEndpoint(config) : config.endpointUrl;
    if (const auto at = url.rfind(path); at != std::string::npos) {
        url.resize(at);
    }
    return url;
}

} // namespace

std::string Written(const json& value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

json ArgumentsOf(const ChatToolCall& call) {
    auto arguments = json::parse(call.arguments, nullptr, false);
    return arguments.is_object() ? arguments : json::object();
}

bool HasRaw(const ChatTurn& turn, const LlmConfig& config) {
    return !turn.raw.empty() && turn.rawModel == config.model;
}

ChatHttpRequest MakeChatRequest(const LlmConfig& config, const ChatRequest& request) {
    ChatHttpRequest made{HttpLlmClient::ResolveEndpoint(config), HttpLlmClient::BuildAuthHeaders(config), {}};
    switch (config.provider) {
    case LlmProvider::Claude:
        made.headers = ClaudeHeaders(config);
        made.body = Written(ClaudeBody(config, request));
        break;
    case LlmProvider::OpenAI:
    case LlmProvider::LlamaCpp:
        made.body = Written(OpenAiBody(config, request));
        break;
    case LlmProvider::Gemini:
        if (config.endpointUrl.empty()) {
            made.url = "https://generativelanguage.googleapis.com/v1beta/models/" + QByteArray::fromStdString(config.model).toPercentEncoding().toStdString() +
                       ":streamGenerateContent?alt=sse";
        }
        made.body = Written(GeminiBody(config, request));
        break;
    case LlmProvider::Ollama:
        made.body = Written(OllamaBody(config, request));
        break;
    }
    return made;
}

ChatHttpRequest MakeModelListRequest(const LlmConfig& config) {
    switch (config.provider) {
    case LlmProvider::Claude:
        return {Root(config, "/messages") + "/models?limit=100", ClaudeHeaders(config), {}};
    case LlmProvider::Gemini:
        return {"https://generativelanguage.googleapis.com/v1beta/models?pageSize=200", HttpLlmClient::BuildAuthHeaders(config), {}};
    case LlmProvider::Ollama:
        return {Root(config, "/chat") + "/tags", {}, {}};
    case LlmProvider::OpenAI:
    case LlmProvider::LlamaCpp:
        break;
    }
    return {Root(config, "/chat/completions") + "/models", HttpLlmClient::BuildAuthHeaders(config), {}};
}

std::vector<std::string> ReadModelList(LlmProvider provider, const std::string& body) {
    const json answer = json::parse(body, nullptr, false);
    const bool isNamed = provider == LlmProvider::Gemini || provider == LlmProvider::Ollama;
    const char* const list = isNamed ? "models" : "data";
    std::vector<std::string> models;
    if (!answer.is_object() || !answer.contains(list) || !answer[list].is_array()) {
        return models;
    }
    for (const auto& item : answer[list]) {
        const char* const key = isNamed ? "name" : "id";
        if (!item.is_object() || !item.contains(key) || !item[key].is_string()) {
            continue;
        }
        std::string name = item[key].get<std::string>();
        if (provider == LlmProvider::Gemini) {
            const json methods = item.value("supportedGenerationMethods", json::array());
            if (std::find(methods.begin(), methods.end(), "generateContent") == methods.end()) {
                continue;
            }
            name = name.substr(name.rfind('/') + 1);
        }
        models.push_back(std::move(name));
    }
    return models;
}

std::string ReadErrorText(const std::string& body) {
    json answer = json::parse(body, nullptr, false);
    if (answer.is_array() && !answer.empty()) { // Gemini
        answer = json(answer.front());
    }
    if (!answer.is_object() || !answer.contains("error")) {
        return {};
    }
    const json& error = answer["error"];
    if (error.is_string()) {
        return error.get<std::string>();
    }
    return error.is_object() && error.contains("message") && error["message"].is_string() ? error["message"].get<std::string>() : std::string();
}

std::unique_ptr<ChatReader> ChatReader::Make(const LlmConfig& config, ChatEvents events) {
    switch (config.provider) {
    case LlmProvider::Claude:
        return MakeClaudeReader(config, std::move(events));
    case LlmProvider::Gemini:
        return MakeGeminiReader(config, std::move(events));
    case LlmProvider::Ollama:
        return MakeOllamaReader(config, std::move(events));
    case LlmProvider::OpenAI:
    case LlmProvider::LlamaCpp:
        break;
    }
    return MakeOpenAiReader(config, std::move(events));
}

void ChatReader::Feed(std::string_view piece) {
    rest_ += piece;
    std::size_t start = 0;
    for (auto end = rest_.find('\n'); end != std::string::npos; end = rest_.find('\n', start)) {
        ReadLine(rest_.substr(start, end - start));
        start = end + 1;
    }
    rest_.erase(0, start);
}

// Every provider writes one JSON object per line, most of them behind "data:".
void ChatReader::ReadLine(std::string line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    if (line.starts_with(kData)) {
        line.erase(0, kData.size());
    }
    line.erase(0, line.find_first_not_of(' '));
    if (!line.starts_with('{') || !reply_.error.empty()) {
        return; // Blank lines, names of events, and "[DONE]"
    }
    if (const std::string error = ReadErrorText(line); !error.empty()) {
        reply_.error = error;
        return;
    }
    try {
        ReadEvent(line);
    } catch (const json::exception&) {
        reply_.error = "The answer could not be read";
    }
}

ChatReply ChatReader::Finish() {
    ReadLine(std::exchange(rest_, {}));
    reply_.turn.role = ChatTurn::Role::Assistant;
    if (reply_.error.empty() && !isComplete_) {
        reply_.error = "The answer ended too early";
    }
    if (!reply_.error.empty()) {
        reply_.end = ChatReply::End::Failed;
        return std::move(reply_);
    }
    Complete();
    return std::move(reply_);
}

} // namespace spark3d::services::ai
