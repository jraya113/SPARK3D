#include "spark3d/services/mcp/mcp_server.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <map>
#include <sstream>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

// The server on this computer: reads requests over HTTP and answers them.
namespace spark3d::services::mcp {

namespace {

constexpr std::size_t kMaxRequestBytes = 4U * 1024U * 1024U;
constexpr std::chrono::seconds kLongestRequest{5}; // They come from this computer.
constexpr std::string_view kHeaderEnd = "\r\n\r\n";

std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

struct ParsedHttpRequest {
    bool valid = false;
    std::string method;
    std::string target;
    std::map<std::string, std::string> headers; // names in lower case
    std::string body;

    [[nodiscard]] std::string Header(const std::string& name) const {
        const auto it = headers.find(name);
        return it == headers.end() ? std::string{} : it->second;
    }
};

/// Parses the request line and headers. Repeated headers make the request invalid,
/// because two values for Host or Content-Length could be read in different ways.
ParsedHttpRequest ParseHttpHead(const std::string& head) {
    ParsedHttpRequest req;
    std::istringstream lines(head);
    std::string line;
    if (!std::getline(lines, line)) {
        return {};
    }
    std::istringstream requestLine(line);
    if (!(requestLine >> req.method >> req.target)) {
        return {};
    }
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos || colon == 0) {
            return {};
        }
        if (!req.headers.emplace(ToLower(line.substr(0, colon)), Trim(line.substr(colon + 1))).second) {
            return {};
        }
    }
    req.valid = true;
    return req;
}

/// Returns false when the value is not a plain decimal number within the request limit.
bool ParseContentLength(const std::string& text, std::size_t& length) {
    if (text.empty() || text.size() > 9 ||
        !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        return false;
    }
    length = static_cast<std::size_t>(std::stoul(text));
    return length <= kMaxRequestBytes;
}

/// True for localhost, 127.0.0.1 and [::1], with or without a port.
bool IsLoopbackHost(const std::string& hostHeader) {
    std::string host = ToLower(hostHeader);
    const auto bracket = host.rfind(']');
    const auto colon = host.rfind(':');
    if (colon != std::string::npos && (bracket == std::string::npos || colon > bracket)) {
        host.resize(colon);
    }
    return host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

/// Calls `transfer` again when a signal interrupted it before it moved anything.
template <typename Transfer>
auto Uninterrupted(const Transfer& transfer) {
    auto moved = transfer();
#ifndef _WIN32
    while (moved < 0 && errno == EINTR) {
        moved = transfer();
    }
#endif
    return moved;
}

template <typename SocketT>
std::string ReadHttpRequest(SocketT client) {
    std::string raw;
    char buf[4096];
    std::size_t total = 0;
    // The time limit of the socket starts again with every byte, so the whole request has one too.
    const auto deadline = std::chrono::steady_clock::now() + kLongestRequest;

    while (raw.size() <= kMaxRequestBytes && std::chrono::steady_clock::now() < deadline) {
        const auto n = Uninterrupted([&] { return recv(client, buf, sizeof(buf), 0); });
        if (n <= 0) {
            break;
        }
        raw.append(buf, static_cast<std::size_t>(n));
        if (total == 0) {
            const auto headerEnd = raw.find(kHeaderEnd);
            if (headerEnd == std::string::npos) {
                continue;
            }
            std::size_t length = 0;
            const auto head = ParseHttpHead(raw.substr(0, headerEnd));
            if (!ParseContentLength(head.Header("content-length"), length)) {
                break; // HandleHttpRequest answers with the reason.
            }
            total = headerEnd + kHeaderEnd.size() + length;
        }
        if (raw.size() >= total) {
            break;
        }
    }
    return raw;
}

const char* StatusText(int statusCode) {
    switch (statusCode) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 415: return "Unsupported Media Type";
    default: return "Internal Server Error";
    }
}

template <typename SocketT>
void SendHttpResponse(SocketT client, const McpServer::HttpReply& reply) {
    std::ostringstream http;
    http << "HTTP/1.1 " << reply.status << ' ' << StatusText(reply.status) << "\r\n"
         << "Content-Type: application/json\r\n"
         << "Content-Length: " << reply.body.size() << "\r\n"
         << "Connection: close\r\n\r\n"
         << reply.body;
    const std::string raw = http.str();
#ifdef MSG_NOSIGNAL
    constexpr int kSendFlags = MSG_NOSIGNAL; // A client that hangs up must not end the process.
#else
    constexpr int kSendFlags = 0;
#endif
    const char* ptr = raw.data();
    std::size_t remaining = raw.size();
    while (remaining > 0) {
        const auto sent = Uninterrupted([&] { return send(client, ptr, static_cast<int>(remaining), kSendFlags); });
        if (sent <= 0) {
            break;
        }
        ptr += sent;
        remaining -= static_cast<std::size_t>(sent);
    }
}

} // namespace

McpServer::HttpReply McpServer::HandleHttpRequest(const std::string& rawRequest) {
    const auto headerEnd = rawRequest.find(kHeaderEnd);
    if (headerEnd == std::string::npos) {
        return {400, R"({"error":"Malformed HTTP request"})"};
    }
    const ParsedHttpRequest req = ParseHttpHead(rawRequest.substr(0, headerEnd));
    if (!req.valid) {
        return {400, R"({"error":"Malformed HTTP request"})"};
    }
    // Listening on loopback does not stop a web page in the user's own browser. Browsers
    // add Origin to cross-site POSTs, and a rebound DNS name shows up in Host.
    if (!IsLoopbackHost(req.Header("host"))) {
        return {403, R"({"error":"Host must be localhost"})"};
    }
    if (req.headers.count("origin") != 0) {
        return {403, R"({"error":"Requests from web pages are not accepted"})"};
    }
    if (req.target != "/mcp") {
        return {404, R"({"error":"Endpoint not found; use POST /mcp"})"};
    }
    if (req.method != "POST") {
        return {405, R"({"error":"Method not allowed; use POST /mcp"})"};
    }
    const std::string contentType = req.Header("content-type");
    if (ToLower(Trim(contentType.substr(0, contentType.find(';')))) != "application/json") {
        return {415, R"({"error":"Content-Type must be application/json"})"};
    }
    if (req.headers.count("content-length") == 0) {
        return {411, R"({"error":"Content-Length is required"})"};
    }
    std::size_t length = 0;
    const std::size_t bodyStart = headerEnd + kHeaderEnd.size();
    if (!ParseContentLength(req.Header("content-length"), length) ||
        rawRequest.size() - bodyStart < length) {
        return {400, R"({"error":"Request body is too large or incomplete"})"};
    }
    const std::string response = HandleJsonRpc(rawRequest.substr(bodyStart, length));
    if (response.empty()) {
        return {202, "{}"};
    }
    return {200, response};
}

bool McpServer::RunHttpServer(int port, std::atomic<bool>& stopFlag, const std::function<void(int port)>& onListening) {
    if (port < 0 || port > 65535) {
        return false; // Otherwise it would listen on another port than the one asked for.
    }
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }
    using SocketT = SOCKET;
    constexpr SocketT kInvalidSock = INVALID_SOCKET;
    auto closeSock = [](SocketT s) { closesocket(s); };
#else
    using SocketT = int;
    constexpr SocketT kInvalidSock = -1;
    auto closeSock = [](SocketT s) { close(s); };
#endif

    SocketT listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSock) {
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    int reuse = 1;
#ifdef _WIN32
    // On Windows SO_REUSEADDR would let another program take over the port.
    constexpr int kAddressOption = SO_EXCLUSIVEADDRUSE;
#else
    constexpr int kAddressOption = SO_REUSEADDR;
#endif
    setsockopt(listenSock, SOL_SOCKET, kAddressOption,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(listenSock, 8) != 0) {
        closeSock(listenSock);
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    // A client that sends nothing must not block the others for long.
    const auto setTimeout = [](SocketT s, int milliseconds) {
#ifdef _WIN32
        const DWORD value = static_cast<DWORD>(milliseconds);
#else
        const timeval value{milliseconds / 1000, (milliseconds % 1000) * 1000};
#endif
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&value), sizeof(value));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&value), sizeof(value));
    };
    if (onListening) {
        sockaddr_in bound{};
        socklen_t length = sizeof(bound);
        getsockname(listenSock, reinterpret_cast<sockaddr*>(&bound), &length);
        onListening(ntohs(bound.sin_port));
    }

    while (!stopFlag.load()) {
        // On Windows a receive timeout does not end accept(), so wait for a client first.
        constexpr int kWaitMs = 200;
#ifdef _WIN32
        fd_set waiting;
        FD_ZERO(&waiting);
        FD_SET(listenSock, &waiting);
        const timeval interval{0, kWaitMs * 1000};
        const int ready = select(0, &waiting, nullptr, nullptr, &interval);
#else
        pollfd waiting{listenSock, POLLIN, 0}; // select() takes no numbers above 1023.
        const int ready = poll(&waiting, 1, kWaitMs);
#endif
        if (ready <= 0) {
            continue;
        }
        SocketT client = accept(listenSock, nullptr, nullptr);
        if (client == kInvalidSock) {
            continue;
        }
        setTimeout(client, 2000);
        SendHttpResponse(client, HandleHttpRequest(ReadHttpRequest(client)));
        closeSock(client);
    }

    closeSock(listenSock);
#ifdef _WIN32
    WSACleanup();
#endif
    return true;
}

} // namespace spark3d::services::mcp
