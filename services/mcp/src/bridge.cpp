#include "spark3d/services/mcp/bridge.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace spark3d::services::mcp {

namespace {

using json = nlohmann::json;

constexpr int kUsualPort = 8765;
const char* const kNotOpen =
    "Spark Designer does not answer. Ask the person to open Spark Designer and to turn the connection on: Manage tab, AI Assistant, Turn On. Then try again.";

#ifdef _WIN32
using SocketT = SOCKET;
constexpr SocketT kNoSocket = INVALID_SOCKET;
void Close(SocketT s) {
    closesocket(s);
}
bool StartNetwork() {
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
}
#else
using SocketT = int;
constexpr SocketT kNoSocket = -1;
void Close(SocketT s) {
    close(s);
}
bool StartNetwork() {
    return true;
}
#endif

std::optional<std::filesystem::path> FolderIn(const char* variable) {
#ifdef _WIN32
    wchar_t* value = nullptr;
    std::size_t size = 0;
    const std::wstring name(variable, variable + std::char_traits<char>::length(variable));
    if (_wdupenv_s(&value, &size, name.c_str()) != 0 || !value) {
        return std::nullopt;
    }
    const std::filesystem::path path(value);
    std::free(value);
#else
    const char* value = std::getenv(variable);
    if (!value) {
        return std::nullopt;
    }
    const std::filesystem::path path(value);
#endif
    return path.empty() ? std::nullopt : std::optional(path);
}

/// Sends a message to SPARK3D and returns the body of the answer, or nothing when it is not there.
std::optional<std::string> Post(int port, const std::string& body) {
    if (!StartNetwork()) {
        return std::nullopt;
    }
    const SocketT s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNoSocket) {
        return std::nullopt;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<unsigned short>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        Close(s);
        return std::nullopt;
    }
    const std::string request = "POST /mcp HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) +
                                "\r\nConnection: close\r\n\r\n" + body;
    for (std::size_t sent = 0; sent < request.size();) {
#ifdef MSG_NOSIGNAL
        constexpr int kFlags = MSG_NOSIGNAL;
#else
        constexpr int kFlags = 0;
#endif
        const auto part = static_cast<int>(std::min<std::size_t>(request.size() - sent, 1 << 20));
        const auto n = send(s, request.data() + sent, static_cast<decltype(sizeof(0))>(part), kFlags);
        if (n <= 0) {
            Close(s);
            return std::nullopt;
        }
        sent += static_cast<std::size_t>(n);
    }
    std::string reply;
    char buffer[16384];
    for (;;) {
        const auto n = recv(s, buffer, sizeof(buffer), 0);
        if (n <= 0) {
            break;
        }
        reply.append(buffer, static_cast<std::size_t>(n));
    }
    Close(s);
    const auto head = reply.find("\r\n\r\n");
    return head == std::string::npos || !reply.starts_with("HTTP/1.") ? std::nullopt : std::optional(reply.substr(head + 4));
}

std::string Result(const json& id, json result) {
    return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}.dump(-1, ' ', false, json::error_handler_t::replace);
}

} // namespace

std::filesystem::path ConnectionFile() {
    if (const auto file = FolderIn("SPARK3D_CONNECTION_FILE")) {
        return *file;
    }
#ifdef _WIN32
    const auto folder = FolderIn("LOCALAPPDATA");
#else
    auto folder = FolderIn("XDG_DATA_HOME");
    if (!folder) {
        if (const auto home = FolderIn("HOME")) {
            folder = *home / ".local" / "share";
        }
    }
#endif
    // The program for work instructions finds this program by this folder, this file, and the tool list_documents, so none of these may change.
    return folder.value_or(std::filesystem::path()) / "SPARK3D" / "assistant.json";
}

bool WriteConnectionInfo(const std::filesystem::path& file, const ConnectionInfo& info) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    const auto fresh = std::filesystem::path(file).concat(".new");
    {
        std::ofstream out(fresh, std::ios::binary);
        out << json{{"port", info.port}, {"replies", json::parse(info.replies, nullptr, false)}}.dump();
        if (!out) {
            return false;
        }
    }
    std::filesystem::rename(fresh, file, ec);
    return !ec;
}

ConnectionInfo ReadConnectionInfo(const std::filesystem::path& file) {
    ConnectionInfo info{kUsualPort, "{}"};
    std::ifstream in(file, std::ios::binary);
    const auto content = json::parse(std::string(std::istreambuf_iterator<char>(in), {}), nullptr, false);
    if (content.is_object()) {
        if (const auto port = content.find("port"); port != content.end() && port->is_number_integer() && *port > 0 && *port < 65536) {
            info.port = *port;
        }
        if (const auto replies = content.find("replies"); replies != content.end() && replies->is_object()) {
            info.replies = replies->dump();
        }
    }
    return info;
}

std::string Bridge::Answer(const std::string& message) {
    const auto request = json::parse(message, nullptr, false);
    const auto info = ReadConnectionInfo(file_); // Read again each time, as SPARK3D may have started meanwhile
    if (const auto reply = Post(info.port, message)) {
        // A line stands for one message.
        std::string line = *reply;
        std::erase_if(line, [](char c) { return c == '\n' || c == '\r'; });
        return line;
    }
    if (!request.is_object() || !request.contains("id") || !request.contains("method") || !request["method"].is_string()) {
        return {}; // A notification
    }
    const auto& id = request["id"];
    const auto method = request["method"].get<std::string>();
    const auto replies = json::parse(info.replies, nullptr, false);
    if (method == "tools/call") {
        return Result(id, {{"content", json::array({{{"type", "text"}, {"text", kNotOpen}}})}, {"isError", true}});
    }
    if (method == "ping") {
        return Result(id, json::object());
    }
    if (const auto known = replies.find(method); known != replies.end()) {
        json result = *known;
        if (method == "initialize" && request.contains("params") && request["params"].is_object() && request["params"].contains("protocolVersion")) {
            result["protocolVersion"] = request["params"]["protocolVersion"];
        }
        return Result(id, std::move(result));
    }
    if (method == "initialize") {
        const auto params = request.value("params", json::object());
        return Result(id, {{"protocolVersion", params.is_object() ? params.value("protocolVersion", json("2025-06-18")) : json("2025-06-18")},
                           {"serverInfo", {{"name", "spark3d-mcp"}, {"version", SPARK3D_VERSION}}},
                           {"capabilities", {{"tools", json::object()}}},
                           {"instructions", kNotOpen}});
    }
    if (method == "tools/list") {
        return Result(id, {{"tools", json::array()}});
    }
    return json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", -32000}, {"message", kNotOpen}}}}.dump();
}

} // namespace spark3d::services::mcp
