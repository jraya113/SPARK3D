// Anthropic's Messages API
#include "chat_provider.hpp"

#include <map>

namespace spark3d::services::ai {

namespace {

using json = nlohmann::json;

constexpr int kLongestAnswer = 64000;

/// Models since 5.5 answer again with another model when a check has refused by mistake, sum up long
/// conversations by themselves, and tell their progress between tools.
bool IsRecent(const std::string& model) {
    for (const char* name : {"claude-fable-5", "claude-opus-5-5", "claude-opus-5-6", "claude-sonnet-5-5", "claude-sonnet-5-6"}) {
        if (model.starts_with(name)) {
            return true;
        }
    }
    return false;
}

json ToolsOf(const LlmConfig& config, const ChatRequest& request) {
    json tools = json::array();
    const bool canSearch = IsRecent(config.model);
    bool isSearching = false;
    for (const auto& tool : request.tools) {
        json item{{"name", tool.name}, {"description", tool.description}, {"input_schema", json::parse(tool.schemaJson)}, {"eager_input_streaming", true}};
        if (canSearch && !tool.isEssential) {
            item["defer_loading"] = true;
            isSearching = true;
        }
        tools.push_back(std::move(item));
    }
    if (isSearching) {
        // Bare braces would add two lists in place of one object.
        tools.insert(tools.begin(), json::object({{"type", "tool_search_tool_bm25_20251119"}, {"name", "tool_search_tool_bm25"}}));
    }
    return tools;
}

json ResultsOf(const ChatTurn& turn) {
    json content = json::array();
    for (const auto& result : turn.results) {
        json parts = json::array();
        if (!result.pngBase64.empty()) {
            parts.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", "image/png"}, {"data", result.pngBase64}}}});
        }
        if (!result.text.empty() || parts.empty()) {
            parts.push_back({{"type", "text"}, {"text", result.text.empty() ? "Done" : result.text}});
        }
        json item{{"type", "tool_result"}, {"tool_use_id", result.callId}, {"content", std::move(parts)}};
        if (!result.ok) {
            item["is_error"] = true;
        }
        content.push_back(std::move(item));
    }
    return content;
}

json AnswerOf(const ChatTurn& turn, const LlmConfig& config) {
    if (HasRaw(turn, config)) {
        return json::parse(turn.raw);
    }
    json content = json::array();
    if (!turn.text.empty() || turn.calls.empty()) {
        content.push_back({{"type", "text"}, {"text", turn.text.empty() ? "(no answer)" : turn.text}});
    }
    for (const auto& call : turn.calls) {
        content.push_back({{"type", "tool_use"}, {"id", call.id}, {"name", call.name}, {"input", ArgumentsOf(call)}});
    }
    return content;
}

class ClaudeReader final : public ChatReader {
public:
    ClaudeReader(const LlmConfig& config, ChatEvents events) : model_(config.model), events_(std::move(events)) {}

private:
    void ReadEvent(const std::string& text) override {
        const json event = json::parse(text);
        const std::string type = event.value("type", "");
        if (type == "message_start") {
            Count(event.at("message").value("usage", json::object()));
        } else if (type == "content_block_start") {
            blocks_[event.at("index").get<int>()] = event.at("content_block");
        } else if (type == "content_block_delta") {
            Add(event.at("index").get<int>(), event.at("delta"));
        } else if (type == "content_block_stop") {
            const json& block = blocks_[event.at("index").get<int>()];
            if (events_.note && block.value("type", "") == "thinking" && !block.value("thinking", "").empty()) {
                events_.note(block["thinking"].get<std::string>());
            }
        } else if (type == "message_delta") {
            if (const json& delta = event.at("delta"); delta.contains("stop_reason") && delta["stop_reason"].is_string()) {
                stop_ = delta["stop_reason"].get<std::string>();
            }
            Count(event.value("usage", json::object()));
        } else if (type == "message_stop") {
            isComplete_ = true;
        }
    }

    void Add(int index, const json& delta) {
        json& block = blocks_[index];
        const std::string type = delta.value("type", "");
        if (type == "input_json_delta") {
            inputs_[index] += delta.at("partial_json").get<std::string>();
            return;
        }
        // Each other delta names the fields that it continues.
        for (const auto& [key, value] : delta.items()) {
            if (key == "type" || value.is_null()) {
                continue;
            }
            if (key == "citation") {
                block["citations"].push_back(value);
            } else if (value.is_string() && block.contains(key) && block[key].is_string()) {
                block[key] = block[key].get<std::string>() + value.get<std::string>();
            } else {
                block[key] = value;
            }
        }
        if (type == "text_delta" && events_.text) {
            events_.text(delta.at("text").get<std::string>());
        }
    }

    void Count(const json& usage) {
        const auto input = usage.value("input_tokens", 0LL) + usage.value("cache_creation_input_tokens", 0LL) + usage.value("cache_read_input_tokens", 0LL);
        reply_.inputTokens = std::max(reply_.inputTokens, input);
        reply_.outputTokens = std::max(reply_.outputTokens, usage.value("output_tokens", 0LL));
    }

    void Complete() override {
        json content = json::array();
        for (auto& [index, block] : blocks_) {
            const std::string type = block.value("type", "");
            if (const auto input = inputs_.find(index); input != inputs_.end()) {
                const json parsed = json::parse(input->second, nullptr, false);
                block["input"] = parsed.is_object() ? parsed : json::object();
            }
            if (type == "text") {
                reply_.turn.text += block.value("text", "");
            } else if (type == "tool_use") {
                const auto input = inputs_.find(index);
                reply_.turn.calls.push_back({block.at("id").get<std::string>(), block.at("name").get<std::string>(),
                                             input == inputs_.end() || input->second.empty() ? Written(block.value("input", json::object())) : input->second});
            }
            content.push_back(block);
        }
        reply_.turn.raw = Written(content);
        reply_.turn.rawModel = model_;
        reply_.end = stop_ == "tool_use"        ? ChatReply::End::WantsTools
                     : stop_ == "pause_turn"    ? ChatReply::End::Paused
                     : stop_ == "refusal"       ? ChatReply::End::Refused
                     : stop_ == "end_turn" || stop_ == "stop_sequence" ? ChatReply::End::Finished
                                                : ChatReply::End::TooLong;
    }

    std::string model_;
    ChatEvents events_;
    std::map<int, json> blocks_;
    std::map<int, std::string> inputs_;
    std::string stop_;
};

} // namespace

std::vector<std::pair<std::string, std::string>> ClaudeHeaders(const LlmConfig& config) {
    std::vector<std::pair<std::string, std::string>> headers{{"anthropic-version", "2026-10-21"}};
    if (!config.apiKey.empty()) {
        headers.emplace_back("x-api-key", config.apiKey);
    }
    if (IsRecent(config.model)) {
        headers.emplace_back("anthropic-beta", "server-side-fallback-2026-07-01,compact-2026-01-12,thinking-display-updates-2026-08-18");
    }
    return headers;
}

json ClaudeBody(const LlmConfig& config, const ChatRequest& request) {
    json messages = json::array();
    for (const auto& turn : request.turns) {
        switch (turn.role) {
        case ChatTurn::Role::User:
            messages.push_back({{"role", "user"}, {"content", turn.text}});
            break;
        case ChatTurn::Role::Assistant:
            messages.push_back({{"role", "assistant"}, {"content", AnswerOf(turn, config)}});
            break;
        case ChatTurn::Role::Tools:
            messages.push_back({{"role", "user"}, {"content", ResultsOf(turn)}});
            break;
        }
    }
    json body{{"model", config.model},
              {"max_tokens", kLongestAnswer},
              {"stream", true},
              {"cache_control", {{"type", "ephemeral"}}}, // What was sent before is then read at a tenth of its price.
              {"system", json::array({{{"type", "text"}, {"text", request.system}, {"cache_control", {{"type", "ephemeral"}}}}})},
              {"messages", std::move(messages)}};
    if (!request.tools.empty()) {
        body["tools"] = ToolsOf(config, request);
    }
    if (IsRecent(config.model)) {
        body["thinking"] = {{"type", "adaptive"}, {"display", "updates"}};
        body["fallbacks"] = "default";
        body["context_management"] = {{"edits", json::array({{{"type", "compact_20260112"}}})}};
    }
    return body;
}

std::unique_ptr<ChatReader> MakeClaudeReader(const LlmConfig& config, ChatEvents events) {
    return std::make_unique<ClaudeReader>(config, std::move(events));
}

} // namespace spark3d::services::ai
