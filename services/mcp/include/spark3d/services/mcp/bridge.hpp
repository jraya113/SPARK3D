#pragma once

#include <filesystem>
#include <string>

namespace spark3d::services::mcp {

/// What SPARK3D tells the bridge: where it listens, and its answers to the questions that an AI
/// program asks when it starts, so that these can be answered while SPARK3D is closed.
struct ConnectionInfo {
    int port = 0;
    std::string replies; // JSON: a result for each of "initialize", "tools/list" and "prompts/list"
};

/// The file that holds it, in the folder for the data of programs. SPARK3D_CONNECTION_FILE names
/// another one.
[[nodiscard]] std::filesystem::path ConnectionFile();
/// Returns false when the file cannot be written.
bool WriteConnectionInfo(const std::filesystem::path& file, const ConnectionInfo& info);
/// The usual port and no replies when there is no such file.
[[nodiscard]] ConnectionInfo ReadConnectionInfo(const std::filesystem::path& file);

/// Carries messages between an AI program that starts its tools itself and talks to them by
/// standard input and output, such as the Claude desktop app, and the running SPARK3D.
class Bridge {
public:
    explicit Bridge(std::filesystem::path file) : file_(std::move(file)) {}

    /// The answer to one JSON-RPC message, or an empty text when it needs none.
    [[nodiscard]] std::string Answer(const std::string& message);

private:
    std::filesystem::path file_;
};

} // namespace spark3d::services::mcp
