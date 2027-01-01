#include "json_rpc.hpp"

#include <stdexcept>

namespace spark3d::services::mcp {

std::string Dump(const json& value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string MakeError(const json& id, int code, const std::string& message) {
    return Dump(json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", message}}},
    });
}

std::string MakeResult(const json& id, const json& result) {
    return Dump(json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result},
    });
}

json ParseBounded(const std::string& text) {
    constexpr int kMaxDepth = 64;
    return json::parse(text, [](int depth, json::parse_event_t, json&) {
        if (depth > kMaxDepth) {
            throw std::runtime_error("JSON is nested too deeply");
        }
        return true;
    });
}

} // namespace spark3d::services::mcp
