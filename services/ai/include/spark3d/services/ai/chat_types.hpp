#pragma once

#include <string>
#include <vector>

namespace spark3d::services::ai {

/// A tool that a model may use.
struct ChatTool {
    std::string name;
    std::string description;
    std::string schemaJson;  // JSON Schema of the arguments
    bool isEssential = true; // Else a provider that can search tools leaves it out until the model looks for it.
};

struct ChatToolCall {
    std::string id;
    std::string name;
    std::string arguments; // JSON, exactly as the model wrote it. It can be broken.
};

struct ChatToolResult {
    std::string callId;
    std::string name;
    std::string text;
    std::string pngBase64;
    bool ok = true;
};

/// One entry of a conversation. Entries are only added, never changed: some models check that.
struct ChatTurn {
    enum class Role { User, Assistant, Tools };
    Role role = Role::User;
    std::string text;
    std::vector<ChatToolCall> calls;     // Assistant
    std::vector<ChatToolResult> results; // Tools
    /// What the provider wrote, to be sent back to the same model as it is, with its hidden reasoning.
    std::string raw;
    std::string rawModel;
};

struct ChatRequest {
    std::string system;
    std::vector<ChatTool> tools;
    std::vector<ChatTurn> turns;
};

struct ChatReply {
    enum class End {
        Finished,
        WantsTools,
        Paused,  // The provider wants the same conversation again to go on.
        TooLong, // Cut off at the length limit
        Refused,
        Failed,
    };
    End end = End::Failed;
    ChatTurn turn;
    std::string error;
    long long inputTokens = 0;
    long long outputTokens = 0;
};

} // namespace spark3d::services::ai
