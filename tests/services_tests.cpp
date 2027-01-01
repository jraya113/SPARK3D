#include "spark3d/document/document_session.hpp"
#include "spark3d/services/mcp/bridge.hpp"
#include "spark3d/services/mcp/mcp_server.hpp"
#include "spark3d/services/voice/speech_to_text.hpp"

#ifdef SPARK3D_HAS_AI
#include "spark3d/services/ai/llm_client.hpp"
#endif

#ifdef SPARK3D_HAS_CLOUD
#include "credential_name.hpp"
#include "spark3d/services/cloud/storage_provider.hpp"

#include <QCoreApplication>
#include <QTcpServer>
#include <QTcpSocket>
#endif

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using json = nlohmann::json;
using spark3d::document::DocumentSession;
using spark3d::services::mcp::McpServer;
using spark3d::services::voice::WisprFlowProvider;

TEST(ServicesTest, McpJsonRpcLifecycleCadEditsBoundariesAndSummary) {
    DocumentSession session;
    int viewportRefreshes = 0;
    McpServer server(session, [&]() { ++viewportRefreshes; });

    // Initialize handshake
    const auto initResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})"));
    EXPECT_EQ(initResp["result"]["serverInfo"]["name"], "spark3d-mcp");
    EXPECT_EQ(initResp["result"]["serverInfo"]["version"], SPARK3D_VERSION);

    // Notification returns empty string per JSON-RPC 2.0
    EXPECT_TRUE(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty());

    // tools/list has the commands for the model and those for simulation
    const auto listResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})"));
    ASSERT_TRUE(listResp["result"]["tools"].is_array());
    EXPECT_GE(listResp["result"]["tools"].size(), 10U);

    // Transactional CAD edit: add box
    const auto addResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"add_feature","arguments":{"type":"Box","dx":20,"dy":10,"dz":10}}})"));
    EXPECT_FALSE(addResp["result"]["isError"].get<bool>());
    EXPECT_EQ(viewportRefreshes, 1);

    // Query faces on body_1
    const auto facesResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"list_faces","arguments":{"body":"body_1"}}})"));
    const auto facesPayload = json::parse(facesResp["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(facesPayload.size(), 6U);
    const std::string face0 = facesPayload[0]["id"].get<std::string>();

    // Query edges and verify invalid fillet radius auto-rolls back via safety gate
    const auto edgesResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"list_edges","arguments":{"body":"body_1"}}})"));
    const auto edgesPayload = json::parse(edgesResp["result"]["content"][0]["text"].get<std::string>());
    const std::string edge0 = edgesPayload[0]["id"].get<std::string>();

    const auto badFilletResp = json::parse(server.HandleJsonRpc(
        json{
            {"jsonrpc", "2.0"},
            {"id", 6},
            {"method", "tools/call"},
            {"params", {
                {"name", "add_feature"},
                {"arguments", {{"type", "Fillet"}, {"body", "body_1"}, {"edges", {edge0}}, {"radius", 99.0}}},
            }},
        }.dump()));
    EXPECT_TRUE(badFilletResp["result"]["isError"].get<bool>());
    EXPECT_FALSE(badFilletResp["result"]["content"][0]["text"].get<std::string>().empty());
    EXPECT_EQ(session.ListFeatures().size(), 1U);
    EXPECT_EQ(viewportRefreshes, 1); // no refresh triggered on rolled-back command

    // Assign Gmsh boundary group
    const auto bcResp = json::parse(server.HandleJsonRpc(
        json{
            {"jsonrpc", "2.0"},
            {"id", 7},
            {"method", "tools/call"},
            {"params", {
                {"name", "mesh_assign_boundary"},
                {"arguments", {{"group_name", "FIXED"}, {"body_id", "body_1"}, {"face_ids", {face0}}}},
            }},
        }.dump()));
    EXPECT_FALSE(bcResp["result"]["isError"].get<bool>());
    ASSERT_EQ(server.GetBoundaries().size(), 1U);
    EXPECT_EQ(server.GetBoundaries()[0].groupName, "FIXED");

    // Read simulation summary
    server.SetSimulationSummary({true, "CalculiX", 498.8, 1.72, "Converged"});
    const auto simResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"sim_get_summary","arguments":{}}})"));
    const auto simPayload = json::parse(simResp["result"]["content"][0]["text"].get<std::string>());
    EXPECT_TRUE(simPayload["available"].get<bool>());
    EXPECT_NEAR(simPayload["maxVonMisesMPa"].get<double>(), 498.8, 1.0e-3);

    // Malformed JSON returns JSON-RPC parse error -32700
    const auto errResp = json::parse(server.HandleJsonRpc("{not-valid-json"));
    EXPECT_EQ(errResp["error"]["code"].get<int>(), -32700);
}

json CallTool(McpServer& server, const std::string& name, const json& arguments) {
    return json::parse(server.HandleJsonRpc(
        json{
            {"jsonrpc", "2.0"},
            {"id", 1},
            {"method", "tools/call"},
            {"params", {{"name", name}, {"arguments", arguments}}},
        }.dump()));
}

const json kBox{{"type", "Box"}, {"dx", 10}, {"dy", 10}, {"dz", 10}};

json Ask(McpServer& server, const std::string& method, const json& params) {
    return json::parse(server.HandleJsonRpc(json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}}.dump()));
}

TEST(ServicesTest, McpTellsWhoCallsAndWhenACallEnds) {
    DocumentSession session;
    McpServer server(session);
    std::vector<std::string> log;
    server.SetClientLog([&](const std::string& name) { log.push_back("is " + name); });
    server.SetCallStart([&](const std::string& tool) { log.push_back("starts " + tool); });
    server.SetCallLog([&](const std::string& tool, bool ok, const std::string& error) { log.push_back(tool + (ok ? " worked" : " failed: " + error)); });
    server.AddTool({"broken", "Throws", R"({"type": "object", "properties": {}})", false,
                    [](const std::string&) -> spark3d::services::mcp::ToolAnswer { throw std::runtime_error("out of order"); }});

    Ask(server, "initialize", {{"clientInfo", {{"name", "helper"}, {"title", "Helper"}}}});
    for (const json& strange : {json::object(), json{{"clientInfo", 5}}, json{{"clientInfo", {{"name", 5}}}}, json{{"clientInfo", {{"name", ""}}}}}) {
        EXPECT_TRUE(Ask(server, "initialize", strange).contains("result")) << strange;
    }
    CallTool(server, "add_feature", kBox);
    EXPECT_EQ(CallTool(server, "broken", json::object())["error"]["code"], -32603);
    EXPECT_EQ(log, (std::vector<std::string>{"is Helper", "starts add_feature", "add_feature worked", "starts broken", "broken failed: out of order"}));
}

TEST(ServicesTest, McpTellsAnAssistantHowToRebuildAPart) {
    DocumentSession session;
    McpServer server(session);
    const auto start = Ask(server, "initialize", {{"protocolVersion", "2024-11-05"}})["result"];
    EXPECT_EQ(start["protocolVersion"], "2024-11-05");
    EXPECT_FALSE(start["instructions"].get<std::string>().empty());
    EXPECT_EQ(Ask(server, "initialize", {{"protocolVersion", "1999-01-01"}})["result"]["protocolVersion"], "2025-06-18");

    const auto prompts = Ask(server, "prompts/list", json::object())["result"]["prompts"];
    ASSERT_EQ(prompts.size(), 1U);
    const auto prompt = Ask(server, "prompts/get", {{"name", "remodel_part"}, {"arguments", {{"body", "Bracket"}}}});
    const auto text = prompt["result"]["messages"][0]["content"]["text"].get<std::string>();
    EXPECT_NE(text.find("the body \"Bracket\""), std::string::npos);
    EXPECT_EQ(text.find("%BODY%"), std::string::npos);
    // Every tool that the text names has to exist.
    std::string all;
    const auto list = Ask(server, "tools/list", json::object());
    for (const auto& tool : list["result"]["tools"]) {
        all += tool["name"].get<std::string>() + " ";
    }
    for (const char* name : {"list_bodies", "list_faces", "list_edges", "cross_section", "compare"}) {
        EXPECT_NE(text.find(name), std::string::npos) << name;
        EXPECT_NE(all.find(name), std::string::npos) << name;
    }
    EXPECT_TRUE(Ask(server, "prompts/get", {{"name", "other"}}).contains("error"));
}

TEST(ServicesTest, McpAsksTheProgramBeforeChangesAndUsesItsTools) {
    DocumentSession session;
    McpServer server(session);
    std::string refusal = "A dialog is open";
    std::vector<std::string> log;
    server.SetChangeGate([&]() { return refusal; });
    server.SetCallLog([&](const std::string& tool, bool ok, const std::string&) { log.push_back(tool + (ok ? " ok" : " failed")); });
    server.AddTool({"look", "Shows the model", R"({"type":"object","properties":{},"required":[]})", false,
                    [](const std::string&) { return spark3d::services::mcp::ToolAnswer{true, {}, "AAAA"}; }});

    const auto blocked = CallTool(server, "add_feature", kBox)["result"];
    EXPECT_TRUE(blocked["isError"].get<bool>());
    EXPECT_EQ(blocked["content"][0]["text"], refusal);
    EXPECT_FALSE(CallTool(server, "list_bodies", json::object())["result"]["isError"].get<bool>()) << "looking is always possible";
    refusal.clear();
    EXPECT_FALSE(CallTool(server, "add_feature", kBox)["result"]["isError"].get<bool>());
    const auto picture = CallTool(server, "look", json::object())["result"]["content"][0];
    EXPECT_EQ(picture["type"], "image");
    EXPECT_EQ(picture["mimeType"], "image/png");
    EXPECT_EQ(log, (std::vector<std::string>{"add_feature failed", "list_bodies ok", "add_feature ok", "look ok"}));

    server.AddTool({"plain", "Takes anything", R"({"type":"object"})", false,
                    [](const std::string&) { return spark3d::services::mcp::ToolAnswer{true, "fine", {}}; }});
    EXPECT_FALSE(CallTool(server, "plain", {{"any", 1}})["result"]["isError"].get<bool>());

    server.SetDocumentThread([](const std::function<void()>&) { return false; });
    EXPECT_TRUE(CallTool(server, "list_bodies", json::object())["result"]["isError"].get<bool>());
}

TEST(ServicesTest, McpListensUntilItIsStopped) {
    DocumentSession session;
    McpServer server(session);
    std::atomic<bool> stop{false};
    std::atomic<int> port{0};
    std::thread thread([&]() { EXPECT_TRUE(server.RunHttpServer(0, stop, [&](int p) { port = p; })); });
    for (int i = 0; i < 200 && port == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_GT(port.load(), 0);
    std::atomic<bool> other{false};
    EXPECT_FALSE(server.RunHttpServer(port, other)) << "the port is taken";
    const auto start = std::chrono::steady_clock::now();
    stop = true;
    thread.join();
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
}

TEST(ServicesTest, McpRefusesAPortThatDoesNotExist) {
    DocumentSession session;
    McpServer server(session);
    std::atomic<bool> stop{true}; // So that a wrongly accepted port ends the test at once.
    for (const int port : {-1, 65536, 65536 + 8080}) {
        bool listened = false;
        EXPECT_FALSE(server.RunHttpServer(port, stop, [&](int) { listened = true; })) << port;
        EXPECT_FALSE(listened) << port;
    }
}

#ifndef _WIN32 // Only the test uses POSIX sockets; the limit is the same code there.
TEST(ServicesTest, McpEndsARequestThatComesTooSlowly) {
    DocumentSession session;
    McpServer server(session);
    std::atomic<bool> stop{false};
    std::atomic<int> port{0};
    std::thread thread([&]() { EXPECT_TRUE(server.RunHttpServer(0, stop, [&](int p) { port = p; })); });
    for (int i = 0; i < 200 && port == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(static_cast<uint16_t>(port.load()));
    ASSERT_EQ(connect(client, reinterpret_cast<const sockaddr*>(&to), sizeof(to)), 0);
    const auto start = std::chrono::steady_clock::now();
    bool ended = false;
    while (!ended && std::chrono::steady_clock::now() - start < std::chrono::seconds(12)) {
        static_cast<void>(send(client, "a", 1, MSG_NOSIGNAL));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        char answer[64];
        ended = recv(client, answer, sizeof(answer), MSG_DONTWAIT) >= 0;
    }
    close(client);
    stop = true;
    thread.join();
    EXPECT_TRUE(ended);
}
#endif

TEST(ServicesTest, McpReturnsErrorsForBadlyTypedInput) {
    DocumentSession session;
    McpServer server(session);

    const std::string deepId = std::string(200000, '[') + std::string(200000, ']');
    const std::vector<std::pair<std::string, int>> badRequests{
        {R"([])", -32600},
        {R"({"jsonrpc":2,"id":1,"method":"ping"})", -32600},
        {R"({"jsonrpc":"2.0","id":{},"method":"ping"})", -32600},
        {R"({"jsonrpc":"2.0","id":1,"method":5})", -32600},
        {R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":[]})", -32602},
        {R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":7}})", -32602},
        {R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"no_such_tool"}})", -32602},
        {R"({"jsonrpc":"2.0","method":"ping","id":)" + deepId + "}", -32700},
    };
    for (const auto& [request, code] : badRequests) {
        const auto response = json::parse(server.HandleJsonRpc(request));
        EXPECT_EQ(response["error"]["code"], code) << request.substr(0, 100);
    }

    const std::vector<std::pair<std::string, json>> badCalls{
        {"add_feature", "not an object"},
        {"add_feature", json::object()},
        {"add_feature", {{"type", 5}}},
        {"add_feature", {{"type", "Hole"}, {"at", {1, 2, "three"}}}},
        {"add_feature", {{"type", "Fillet"}, {"edges", {1, 2}}}},
        {"remove_feature", {{"feature", "f"}, {"withDependents", "yes"}}},
        {"cross_section", {{"plane", "AB"}}},
        {"cross_section", {{"normal", {1, 2}}}},
        {"mesh_assign_boundary", {{"face_ids", json::array()}}},
        {"automation_trade_study", {{"feature_id", "f"}, {"values", {"a"}}}},
        {"automation_trade_study", {{"feature_id", "f"}, {"values", std::vector<double>(201, 1.0)}}},
        {"automation_trade_study", {{"feature_id", "f"}, {"values", {1}}, {"rules", {5}}}},
    };
    for (const auto& [tool, arguments] : badCalls) {
        const auto response = CallTool(server, tool, arguments);
        ASSERT_TRUE(response.contains("error")) << tool << ' ' << arguments;
        EXPECT_EQ(response["error"]["code"], -32602) << tool << ' ' << arguments;
    }
    EXPECT_TRUE(session.ListBodies().empty());
}

TEST(ServicesTest, McpLeavesOutOptionsThatHoldNothing) {
    DocumentSession session;
    McpServer server(session);
    std::string got;
    server.AddTool({"make", "Makes it", R"({"type":"object","required":["name"],"additionalProperties":false,"properties":{
        "name":{"type":"string"},"note":{"type":"string"},"sketch":{"type":"string"},"size":{"type":"number"},"way":{"type":"string","enum":["up","down"]},
        "parts":{"type":"array","items":{"type":"object","properties":{"at":{"type":"array","items":{"type":"number"}}}}}}})",
                    false, [&](const std::string& arguments) {
                        got = arguments;
                        return spark3d::services::mcp::ToolAnswer{};
                    }});
    const auto response = CallTool(server, "make",
                                   {{"name", "box"}, {"note", ""}, {"sketch", nullptr}, {"size", ""}, {"way", ""}, {"parts", {{{"at", nullptr}}, {{"at", {1}}}}}});
    ASSERT_FALSE(response.contains("error")) << response;
    EXPECT_EQ(json::parse(got), json::parse(R"({"name":"box","note":"","parts":[{},{"at":[1]}]})")) << got;
    EXPECT_TRUE(CallTool(server, "make", {{"name", nullptr}}).contains("error")) << "it is needed";
    EXPECT_TRUE(CallTool(server, "make", {{"name", "box"}, {"size", "big"}}).contains("error"));
}

TEST(ServicesTest, McpToolsPublishInputSchemas) {
    DocumentSession session;
    McpServer server(session);
    const auto response = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
    for (const auto& tool : response["result"]["tools"]) {
        ASSERT_TRUE(tool.contains("inputSchema")) << tool;
        const auto& schema = tool["inputSchema"];
        EXPECT_EQ(schema["type"], "object") << tool;
        ASSERT_TRUE(schema["properties"].is_object()) << tool;
        ASSERT_TRUE(schema["required"].is_array()) << tool;
        for (const auto& name : schema["required"]) {
            EXPECT_TRUE(schema["properties"].contains(name.get<std::string>())) << tool;
        }
        for (const auto& property : schema["properties"]) {
            EXPECT_TRUE(property.is_object() && property.contains("type")) << tool;
        }
    }
}

TEST(ServicesTest, McpRefreshesAfterPartlyFailedTradeStudy) {
    DocumentSession session;
    int refreshes = 0;
    McpServer server(session, [&]() { ++refreshes; });
    ASSERT_FALSE(CallTool(server, "add_feature", kBox)["result"]["isError"].get<bool>());
    ASSERT_EQ(refreshes, 1);
    const double before = session.ListBodies().front().volume;

    // The first value is applied, the second one is impossible.
    const auto response = CallTool(server, "automation_trade_study",
                                   {{"feature_id", session.ListFeatures().front().id},
                                    {"values", {25.0, -5.0}}});
    EXPECT_TRUE(response["result"]["isError"].get<bool>());
    EXPECT_NE(session.ListBodies().front().volume, before);
    EXPECT_EQ(refreshes, 2);
}

TEST(ServicesTest, McpHttpAcceptsLocalProgramsAndRefusesWebPages) {
    DocumentSession session;
    McpServer server(session);
    const std::string body =
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"add_feature","arguments":{"type":"Box","dx":10,"dy":10,"dz":10}}})";
    const auto post = [&](const std::string& headers, const std::string& target = "/mcp") {
        return server.HandleHttpRequest("POST " + target + " HTTP/1.1\r\n" + headers +
                                        "Content-Length: " + std::to_string(body.size()) +
                                        "\r\n\r\n" + body).status;
    };
    const std::string jsonType = "Content-Type: application/json\r\n";

    // What a browser sends for a page on another site, and after DNS rebinding.
    EXPECT_EQ(post("Host: 127.0.0.1:8765\r\nOrigin: https://evil.example\r\n" + jsonType), 403);
    EXPECT_EQ(post("Host: 127.0.0.1:8765\r\nOrigin: null\r\nContent-Type: text/plain\r\n"), 403);
    EXPECT_EQ(post("Host: evil.example:8765\r\n" + jsonType), 403);
    EXPECT_EQ(post("Host: localhost.evil.example\r\n" + jsonType), 403);
    EXPECT_EQ(post(jsonType), 403);
    EXPECT_EQ(post("Host: localhost\r\nContent-Type: text/plain\r\n"), 415);
    EXPECT_EQ(post("Host: localhost\r\n"), 415);
    EXPECT_EQ(post("Host: localhost\r\nHost: evil.example\r\n" + jsonType), 400);
    EXPECT_EQ(post("Host: localhost\r\n" + jsonType, "/other"), 404);
    EXPECT_EQ(server.HandleHttpRequest("GET /mcp HTTP/1.1\r\nHost: localhost\r\n\r\n").status, 405);
    EXPECT_EQ(server.HandleHttpRequest("POST /mcp HTTP/1.1\r\nHost: localhost\r\n" + jsonType +
                                       "\r\n" + body).status, 411);
    for (const char* length : {"-1", "abc", "999999999", "18446744073709551615", "5000"}) {
        EXPECT_EQ(server.HandleHttpRequest("POST /mcp HTTP/1.1\r\nHost: localhost\r\n" + jsonType +
                                           "Content-Length: " + length + "\r\n\r\n" + body).status, 400)
            << length;
    }
    EXPECT_EQ(server.HandleHttpRequest("").status, 400);
    EXPECT_TRUE(session.ListBodies().empty());

    EXPECT_EQ(post("Host: 127.0.0.1:8765\r\ncontent-type: application/json; charset=utf-8\r\n"), 200);
    EXPECT_EQ(post("Host: [::1]:8765\r\n" + jsonType), 200);
    EXPECT_EQ(session.ListBodies().size(), 2U);
}

TEST(ServicesTest, McpServerIsThreadSafeUnderConcurrentQueries) {
    DocumentSession session;
    McpServer server(session);
    const auto seedResp = server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"add_feature","arguments":{"type":"Box","dx":10,"dy":10,"dz":10}}})");
    ASSERT_FALSE(seedResp.empty());

    std::vector<std::thread> threads;
    std::atomic<int> okCount{0};
    for (int i = 0; i < 6; ++i) {
        threads.emplace_back([&]() {
            for (int k = 0; k < 20; ++k) {
                const auto r = json::parse(server.HandleJsonRpc(
                    R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_faces","arguments":{"body":"body_1"}}})"));
                if (!r["result"]["isError"].get<bool>()) {
                    ++okCount;
                }
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(okCount.load(), 120);
}

TEST(ServicesTest, McpStdioStreamIsolatesLibraryStdoutNoise) {
    DocumentSession session;
    // Simulate a noisy callback / library writing directly to std::cout during mutation.
    McpServer server(session, [&]() {
        std::cout << "NOISY_LIBRARY_WARNING_MUST_NOT_CORRUPT_JSONRPC\n";
    });

    std::istringstream in(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"add_feature","arguments":{"type":"Box","dx":5,"dy":5,"dz":5}}})"
        "\n");
    std::ostringstream out;
    server.RunStreamLoop(in, out);

    const std::string output = out.str();
    EXPECT_EQ(output.find("NOISY_LIBRARY_WARNING"), std::string::npos);
    const auto parsed = json::parse(output);
    EXPECT_EQ(parsed["id"].get<int>(), 1);
    EXPECT_FALSE(parsed["result"]["isError"].get<bool>());
}

TEST(ServicesTest, TheBridgeAnswersWithoutTheProgram) {
    namespace mcp = spark3d::services::mcp;
    const auto file = std::filesystem::temp_directory_path() / "spark3d_bridge_test" / "assistant.json";
    std::filesystem::remove(file);
    mcp::Bridge bridge(file);
    // Port 1 has nobody listening.
    ASSERT_TRUE(mcp::WriteConnectionInfo(file, {1, R"({"tools/list": {"tools": [{"name": "undo"}]}})"}));
    EXPECT_EQ(mcp::ReadConnectionInfo(file).port, 1);
    EXPECT_EQ(json::parse(bridge.Answer(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"))["result"]["tools"][0]["name"], "undo");
    const auto start = json::parse(bridge.Answer(R"({"jsonrpc":"2.0","id":"a","method":"initialize","params":{"protocolVersion":"2024-11-05"}})"));
    EXPECT_EQ(start["id"], "a");
    EXPECT_EQ(start["result"]["protocolVersion"], "2024-11-05");
    EXPECT_TRUE(json::parse(bridge.Answer(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"undo"}})"))["result"]["isError"].get<bool>());
    EXPECT_TRUE(json::parse(bridge.Answer(R"({"jsonrpc":"2.0","id":3,"method":"ping"})"))["result"].is_object());
    EXPECT_TRUE(json::parse(bridge.Answer(R"({"jsonrpc":"2.0","id":4,"method":"prompts/list"})")).contains("error"));
    EXPECT_TRUE(bridge.Answer(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty());
    EXPECT_TRUE(bridge.Answer("not json").empty());
    // A file that is damaged counts as missing.
    std::ofstream(file) << "{";
    EXPECT_EQ(mcp::ReadConnectionInfo(file).port, 8765);
    std::filesystem::remove_all(file.parent_path());
}

TEST(ServicesTest, SpeechProvidersSayWhenTheyCannotWork) {
    using spark3d::services::voice::WhisperCppProvider;
    const std::vector<std::int16_t> silence(160, 0);

    WisprFlowProvider wispr("some-key");
    EXPECT_FALSE(wispr.IsAvailable());
    const auto wisprResult = wispr.Transcribe(silence);
    EXPECT_FALSE(wisprResult.ok);
    EXPECT_NE(wisprResult.error.find("not implemented"), std::string::npos);

    WhisperCppProvider whisper("no_such_model.bin");
    EXPECT_FALSE(whisper.IsAvailable());
    for (int i = 0; i < 2; ++i) {
        const auto result = whisper.Transcribe(silence);
        EXPECT_FALSE(result.ok);
        EXPECT_NE(result.error.find("not found"), std::string::npos);
    }
}

#ifdef SPARK3D_HAS_AI
TEST(ServicesTest, AiClientBuildsAndParsesAllProviders) {
    using spark3d::services::ai::HttpLlmClient;
    using spark3d::services::ai::LlmConfig;
    using spark3d::services::ai::LlmProvider;

    const std::vector<spark3d::services::ai::ChatMessage> msgs{{"user", "Hello CAD"}};

    // Gemini
    LlmConfig gem{LlmProvider::Gemini, "", "gemini-2.5-pro", "TEST_KEY"};
    EXPECT_NE(HttpLlmClient::BuildRequestPayload(gem, msgs, "Sys").find("systemInstruction"), std::string::npos);
    EXPECT_EQ(HttpLlmClient::ParseResponsePayload(
                  LlmProvider::Gemini,
                  R"({"candidates":[{"content":{"parts":[{"text":"hi gemini"}]}}]})").text,
              "hi gemini");

    // Claude
    LlmConfig cld{LlmProvider::Claude, "", "claude-sonnet-4", "TEST_KEY"};
    EXPECT_NE(HttpLlmClient::BuildRequestPayload(cld, msgs, "Sys").find("max_tokens"), std::string::npos);
    EXPECT_EQ(HttpLlmClient::ParseResponsePayload(
                  LlmProvider::Claude,
                  R"({"content":[{"text":"hi claude"}]})").text,
              "hi claude");

    // OpenAI & llama.cpp
    LlmConfig oai{LlmProvider::OpenAI, "", "gpt-4.1", "TEST_KEY"};
    EXPECT_EQ(HttpLlmClient::ParseResponsePayload(
                  LlmProvider::OpenAI,
                  R"({"choices":[{"message":{"content":"hi openai"}}]})").text,
              "hi openai");

    // Ollama
    LlmConfig oll{LlmProvider::Ollama, "", "qwen2.5:14b", ""};
    EXPECT_NE(HttpLlmClient::ResolveEndpoint(oll).find("11434"), std::string::npos);
    EXPECT_EQ(HttpLlmClient::ParseResponsePayload(
                  LlmProvider::Ollama,
                  R"({"message":{"content":"hi ollama"}})").text,
              "hi ollama");
}

TEST(ServicesTest, AiKeysStayOutOfUrlsAndUnencryptedConnections) {
    using spark3d::services::ai::HttpLlmClient;
    using spark3d::services::ai::LlmConfig;
    using spark3d::services::ai::LlmProvider;
    using Headers = std::vector<std::pair<std::string, std::string>>;

    const LlmConfig gemini{LlmProvider::Gemini, "", "some/model", "TEST_KEY"};
    const auto url = HttpLlmClient::ResolveEndpoint(gemini);
    EXPECT_EQ(url.find("TEST_KEY"), std::string::npos);
    EXPECT_NE(url.find("/models/some%2Fmodel:generateContent"), std::string::npos);
    EXPECT_EQ(HttpLlmClient::BuildAuthHeaders(gemini), (Headers{{"x-goog-api-key", "TEST_KEY"}}));
    EXPECT_EQ(HttpLlmClient::BuildAuthHeaders({LlmProvider::Claude, "", "m", "TEST_KEY"}),
              (Headers{{"anthropic-version", "2023-06-01"}, {"x-api-key", "TEST_KEY"}}));
    EXPECT_EQ(HttpLlmClient::BuildAuthHeaders({LlmProvider::OpenAI, "", "m", "TEST_KEY"}),
              (Headers{{"Authorization", "Bearer TEST_KEY"}}));
    EXPECT_TRUE(HttpLlmClient::BuildAuthHeaders({LlmProvider::Ollama, "", "m", ""}).empty());

    // Both are refused before any connection is made.
    HttpLlmClient clearText({LlmProvider::OpenAI, "http://llm.example.com/v1", "m", "TEST_KEY"});
    EXPECT_NE(clearText.Complete({{"user", "hi"}}).error.find("without https"), std::string::npos);
    HttpLlmClient noModel({LlmProvider::Claude, "", "", "TEST_KEY"});
    EXPECT_NE(noModel.Complete({{"user", "hi"}}).error.find("No model"), std::string::npos);
}
#endif

#ifdef SPARK3D_HAS_CLOUD
TEST(ServicesTest, CredentialNamesKeepLettersOutsideEnglish) {
    using spark3d::services::cloud::CredentialName;
    EXPECT_EQ(CredentialName("SPARK3D Google Drive", "client"), L"SPARK3D Google Drive/client");
    EXPECT_EQ(CredentialName("Werkst\xC3\xBC" "ck", "\xE2\x82\xAC"), L"Werkst\u00FCck/\u20AC");
}

/// Qt networking needs an application object, which gtest_main does not create.
void EnsureQtApplication() {
    if (QCoreApplication::instance() == nullptr) {
        static int argc = 1;
        static char name[] = "spark3d_services_tests";
        static char* argv[] = {name, nullptr};
        static QCoreApplication app(argc, argv);
    }
}

/// Local HTTP server that records the first line of each request and, when `answer` is set,
/// replies with an empty 200. It runs inside the event loop of the client under test.
class StubHttpServer {
public:
    explicit StubHttpServer(bool answer) {
        server_.listen(QHostAddress::LocalHost);
        QObject::connect(&server_, &QTcpServer::newConnection, [this, answer] {
            QTcpSocket* socket = server_.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, [this, socket, answer] {
                const auto request = socket->readAll().toStdString();
                requestLines.push_back(request.substr(0, request.find('\r')));
                if (answer) {
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                }
            });
        });
    }

    [[nodiscard]] std::string Url() const {
        return "http://127.0.0.1:" + std::to_string(server_.serverPort());
    }

    std::vector<std::string> requestLines;

private:
    QTcpServer server_;
};

TEST(ServicesTest, LocalDiskStorageKeepsKeysInsideItsFolder) {
    namespace fs = std::filesystem;
    const auto base = fs::temp_directory_path() / "spark3d_storage_escape_test";
    fs::remove_all(base);
    fs::create_directories(base);
    const auto secret = base / "secret.txt";
    std::ofstream(secret) << "secret";

    spark3d::services::cloud::LocalDiskStorageProvider store(base / "root");
    std::vector<std::uint8_t> data;
    for (const std::string& key :
         {std::string("../secret.txt"), std::string("parts/../../secret.txt"), secret.string(),
          std::string(), std::string("."), std::string("..")}) {
        EXPECT_FALSE(store.Exists(key)) << key;
        EXPECT_FALSE(store.Download(key, data).ok) << key;
        EXPECT_FALSE(store.Upload(key, {1}).ok) << key;
        EXPECT_FALSE(store.Remove(key).ok) << key;
    }
#ifndef _WIN32 // Creating links needs extra rights on Windows.
    fs::create_directory_symlink(base, base / "root" / "link");
    EXPECT_FALSE(store.Download("link/secret.txt", data).ok);
#endif
    EXPECT_EQ(fs::file_size(secret), 6U);

    // A folder is not a readable file, and names that only look like an escape are fine.
    EXPECT_TRUE(store.Upload("parts/..demo.bin", {1, 2}).ok);
    EXPECT_FALSE(store.Download("parts", data).ok);
    EXPECT_TRUE(store.Download("parts/..demo.bin", data).ok);
    EXPECT_EQ(data.size(), 2U);
    fs::remove_all(base);
}

TEST(ServicesTest, CloudClientsKeepCredentialsOffUnencryptedConnections) {
    using namespace spark3d::services::cloud;
    EnsureQtApplication();

    // Refused before any connection is made.
    StorageConfig config;
    config.endpoint = "http://files.example.com";
    config.bucket = "b";
    config.accessKey = "user";
    config.secretKey = "password";
    std::vector<std::uint8_t> data;
    EXPECT_NE(S3StorageProvider(config).Download("k", data).error.find("without https"), std::string::npos);
    EXPECT_NE(WebDavStorageProvider(config).Download("k", data).error.find("without https"),
              std::string::npos);

    // This computer is fine, and keys are encoded and cannot climb out of the bucket.
    StubHttpServer server(/*answer=*/true);
    config.endpoint = server.Url();
    EXPECT_TRUE(S3StorageProvider(config).Upload("parts/a b?#+.stp", {1}).ok);
    EXPECT_TRUE(WebDavStorageProvider(config).Exists("parts/a b.stp"));
    EXPECT_FALSE(S3StorageProvider(config).Upload("../other/x", {1}).ok);
    EXPECT_FALSE(WebDavStorageProvider(config).Remove("a//b").ok);
    EXPECT_EQ(server.requestLines,
              (std::vector<std::string>{"PUT /b/parts/a%20b%3F%23%2B.stp HTTP/1.1",
                                        "HEAD /b/parts/a%20b.stp HTTP/1.1"}));
}

TEST(ServicesTest, CloudClientsGiveUpOnServersThatDoNotAnswer) {
    using namespace spark3d::services::cloud;
    EnsureQtApplication();
    StubHttpServer silent(/*answer=*/false);

    StorageConfig config;
    config.endpoint = silent.Url();
    config.bucket = "b";
    config.timeoutMs = 200;
    std::vector<std::uint8_t> data;
    EXPECT_FALSE(S3StorageProvider(config).Download("k", data).ok);
}

TEST(ServicesTest, LocalDiskStorageRoundTrip) {
    const auto dir = std::filesystem::temp_directory_path() / "spark3d_storage_test";
    std::filesystem::remove_all(dir);

    spark3d::services::cloud::LocalDiskStorageProvider store(dir);
    const std::vector<std::uint8_t> payload{'S', 'P', 'A', 'R', 'K', '3', 'D'};
    EXPECT_TRUE(store.Upload("parts/demo.bin", payload).ok);
    EXPECT_TRUE(store.Exists("parts/demo.bin"));

    std::vector<std::uint8_t> downloaded;
    EXPECT_TRUE(store.Download("parts/demo.bin", downloaded).ok);
    EXPECT_EQ(downloaded, payload);
    EXPECT_TRUE(store.Remove("parts/demo.bin").ok);
    EXPECT_FALSE(store.Exists("parts/demo.bin"));

    std::filesystem::remove_all(dir);
}

TEST(ServicesTest, S3SigV4Headers) {
    using spark3d::services::cloud::S3StorageProvider;
    using spark3d::services::cloud::StorageConfig;

    StorageConfig cfg;
    cfg.endpoint = "http://localhost:9000";
    cfg.bucket = "spark3d-models";
    cfg.region = "us-east-1";
    cfg.accessKey = "AKIAEXAMPLE";
    cfg.secretKey = "SECRETEXAMPLEKEY";

    const std::vector<std::uint8_t> payload{'S', 'P', 'A', 'R', 'K'};
    const auto sig = S3StorageProvider::BuildSigV4Headers(
        cfg, "PUT", "localhost:9000", "/spark3d-models/part.step", payload, "20261221T000000Z");
    EXPECT_EQ(sig.amzDate, "20261221T000000Z");
    EXPECT_EQ(sig.payloadSha256.size(), 64U);
    EXPECT_NE(sig.authorization.find("AWS4-HMAC-SHA256 Credential=AKIAEXAMPLE/20261221/us-east-1/s3/aws4_request"),
              std::string::npos);
    EXPECT_NE(sig.authorization.find("SignedHeaders=host;x-amz-content-sha256;x-amz-date"),
              std::string::npos);
    const auto sigPos = sig.authorization.find("Signature=");
    ASSERT_NE(sigPos, std::string::npos);
    EXPECT_EQ(sig.authorization.substr(sigPos + 10).size(), 64U);
}
#endif

} // namespace
