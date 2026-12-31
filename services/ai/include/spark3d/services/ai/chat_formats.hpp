#pragma once

#include "spark3d/services/ai/chat_types.hpp"
#include "spark3d/services/ai/llm_client.hpp"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::services::ai {

struct ChatHttpRequest {
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

/// The request that asks a provider for the next answer of a conversation, as a stream.
[[nodiscard]] ChatHttpRequest MakeChatRequest(const LlmConfig& config, const ChatRequest& request);

/// Where a provider lists its models. `headers` holds the key.
[[nodiscard]] ChatHttpRequest MakeModelListRequest(const LlmConfig& config);
/// The models that can chat, from the answer to that. Empty when it cannot be read.
[[nodiscard]] std::vector<std::string> ReadModelList(LlmProvider provider, const std::string& body);

/// The sentence in a provider's error answer, or an empty text.
[[nodiscard]] std::string ReadErrorText(const std::string& body);

/// What arrives while a model writes.
struct ChatEvents {
    std::function<void(const std::string& text)> text;
    /// A line about its progress between two tools
    std::function<void(const std::string& note)> note;
};

/// Puts the stream of one answer together. The pieces may be cut anywhere.
class ChatReader {
public:
    virtual ~ChatReader() = default;
    ChatReader() = default;
    ChatReader(const ChatReader&) = delete;
    ChatReader& operator=(const ChatReader&) = delete;

    void Feed(std::string_view piece);
    /// After the last piece. A stream that ended too early is a failed answer.
    [[nodiscard]] ChatReply Finish();

    [[nodiscard]] static std::unique_ptr<ChatReader> Make(const LlmConfig& config, ChatEvents events);

protected:
    /// One JSON object of the stream
    virtual void ReadEvent(const std::string& json) = 0;
    virtual void Complete() = 0;

    ChatReply reply_;
    bool isComplete_ = false;

private:
    void ReadLine(std::string line);

    std::string rest_;
};

} // namespace spark3d::services::ai
