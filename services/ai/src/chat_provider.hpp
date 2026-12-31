#pragma once

#include "spark3d/services/ai/chat_formats.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::services::ai {

// One file per kind of provider. OpenAI's kind is also spoken by llama.cpp and many other services.
[[nodiscard]] nlohmann::json ClaudeBody(const LlmConfig& config, const ChatRequest& request);
[[nodiscard]] std::vector<std::pair<std::string, std::string>> ClaudeHeaders(const LlmConfig& config);
[[nodiscard]] std::unique_ptr<ChatReader> MakeClaudeReader(const LlmConfig& config, ChatEvents events);

[[nodiscard]] nlohmann::json OpenAiBody(const LlmConfig& config, const ChatRequest& request);
[[nodiscard]] std::unique_ptr<ChatReader> MakeOpenAiReader(const LlmConfig& config, ChatEvents events);

[[nodiscard]] nlohmann::json GeminiBody(const LlmConfig& config, const ChatRequest& request);
[[nodiscard]] std::unique_ptr<ChatReader> MakeGeminiReader(const LlmConfig& config, ChatEvents events);

[[nodiscard]] nlohmann::json OllamaBody(const LlmConfig& config, const ChatRequest& request);
[[nodiscard]] std::unique_ptr<ChatReader> MakeOllamaReader(const LlmConfig& config, ChatEvents events);

/// The arguments of a call as an object. An empty object when the model wrote broken JSON.
[[nodiscard]] nlohmann::json ArgumentsOf(const ChatToolCall& call);
/// True when `turn` holds the words of the model that is asked now.
[[nodiscard]] bool HasRaw(const ChatTurn& turn, const LlmConfig& config);
/// The JSON of a program is UTF-8, but names of files need not be.
[[nodiscard]] std::string Written(const nlohmann::json& value);

} // namespace spark3d::services::ai
