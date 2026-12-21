#pragma once

#include <string>
#include <vector>

namespace spark3d::services::ai {

enum class LlmProvider {
    Gemini,
    Claude,
    OpenAI,
    Ollama,
    LlamaCpp,
};

struct LlmConfig {
    LlmProvider provider = LlmProvider::Ollama;
    std::string endpointUrl; // Overrides default endpoint when set
    std::string model;       // e.g. "gemini-2.5-pro", "claude-sonnet-4", "gpt-4.1", "qwen2.5:14b"
    std::string apiKey;      // Supplied from SecretStore / QtKeychain (never committed!)
    int timeoutMs = 30000;
};

struct ChatMessage {
    std::string role;    // "system", "user", "assistant"
    std::string content;
};

struct LlmResponse {
    bool ok = false;
    std::string text;
    std::string rawJson;
    std::string error;
};

/// Provider-agnostic LLM client interface supporting Cloud APIs (Gemini, Claude, OpenAI)
/// and local offline inference servers (Ollama / llama.cpp).
class ILlmClient {
public:
    virtual ~ILlmClient() = default;
    [[nodiscard]] virtual LlmResponse Complete(
        const std::vector<ChatMessage>& messages,
        const std::string& systemPrompt = {}) = 0;
};

/// HTTP-backed implementation using Qt6::Network.
class HttpLlmClient final : public ILlmClient {
public:
    explicit HttpLlmClient(LlmConfig config);

    [[nodiscard]] LlmResponse Complete(
        const std::vector<ChatMessage>& messages,
        const std::string& systemPrompt = {}) override;

    // Pure helpers exposed for deterministic unit testing without network calls.
    [[nodiscard]] static std::string ResolveEndpoint(const LlmConfig& config);
    [[nodiscard]] static std::string BuildRequestPayload(
        const LlmConfig& config,
        const std::vector<ChatMessage>& messages,
        const std::string& systemPrompt = {});
    [[nodiscard]] static LlmResponse ParseResponsePayload(
        LlmProvider provider,
        const std::string& body);

private:
    LlmConfig config_;
};

} // namespace spark3d::services::ai
