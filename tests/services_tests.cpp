#include "spark3d/document/document_session.hpp"
#include "spark3d/services/mcp/mcp_server.hpp"
#include "spark3d/services/voice/command_router.hpp"
#include "spark3d/services/voice/speech_to_text.hpp"

#ifdef SPARK3D_HAS_AI
#include "spark3d/services/ai/llm_client.hpp"
#endif

#ifdef SPARK3D_HAS_CLOUD
#include "spark3d/services/cloud/remote_solver_client.hpp"
#include "spark3d/services/cloud/storage_provider.hpp"
#endif

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using json = nlohmann::json;
using spark3d::document::DocumentSession;
using spark3d::services::mcp::McpServer;
using spark3d::services::voice::CommandRouter;
using spark3d::services::voice::LocalAction;
using spark3d::services::voice::RouteTier;
using spark3d::services::voice::WisprFlowProvider;

TEST(ServicesTest, McpJsonRpcLifecycleCadEditsBoundariesAndSummary) {
    DocumentSession session;
    int viewportRefreshes = 0;
    McpServer server(session, [&]() { ++viewportRefreshes; });

    // Initialize handshake
    const auto initResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})"));
    EXPECT_EQ(initResp["result"]["serverInfo"]["name"], "spark3d-mcp");

    // Notification returns empty string per JSON-RPC 2.0
    EXPECT_TRUE(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty());

    // tools/list exposes cad_query_faces, cad_add_box, mesh_assign_boundary, sim_get_summary
    const auto listResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})"));
    ASSERT_TRUE(listResp["result"]["tools"].is_array());
    EXPECT_GE(listResp["result"]["tools"].size(), 10U);

    // Transactional CAD edit: add box
    const auto addResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"cad_add_box","arguments":{"dx":20,"dy":10,"dz":10}}})"));
    EXPECT_FALSE(addResp["result"]["isError"].get<bool>());
    EXPECT_EQ(viewportRefreshes, 1);

    // Query faces on body_1
    const auto facesResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"cad_query_faces","arguments":{"body_id":"body_1"}}})"));
    const auto facesPayload = json::parse(facesResp["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(facesPayload["faces"].size(), 6U);
    const std::string face0 = facesPayload["faces"][0]["id"].get<std::string>();

    // Query edges and verify invalid fillet radius auto-rolls back via safety gate
    const auto edgesResp = json::parse(server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"cad_query_edges","arguments":{"body_id":"body_1"}}})"));
    const auto edgesPayload = json::parse(edgesResp["result"]["content"][0]["text"].get<std::string>());
    const std::string edge0 = edgesPayload["edges"][0]["id"].get<std::string>();

    const auto badFilletResp = json::parse(server.HandleJsonRpc(
        json{
            {"jsonrpc", "2.0"},
            {"id", 6},
            {"method", "tools/call"},
            {"params", {
                {"name", "cad_fillet_edges"},
                {"arguments", {{"body_id", "body_1"}, {"edge_ids", {edge0}}, {"radius", 99.0}}},
            }},
        }.dump()));
    EXPECT_TRUE(badFilletResp["result"]["isError"].get<bool>());
    const auto badPayload = json::parse(badFilletResp["result"]["content"][0]["text"].get<std::string>());
    EXPECT_TRUE(badPayload["rolledBack"].get<bool>());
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

TEST(ServicesTest, McpServerIsThreadSafeUnderConcurrentQueries) {
    DocumentSession session;
    McpServer server(session);
    const auto seedResp = server.HandleJsonRpc(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"cad_add_box","arguments":{"dx":10,"dy":10,"dz":10}}})");
    ASSERT_FALSE(seedResp.empty());

    std::vector<std::thread> threads;
    std::atomic<int> okCount{0};
    for (int i = 0; i < 6; ++i) {
        threads.emplace_back([&]() {
            for (int k = 0; k < 20; ++k) {
                const auto r = json::parse(server.HandleJsonRpc(
                    R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"cad_query_faces","arguments":{"body_id":"body_1"}}})"));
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
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"cad_add_box","arguments":{"dx":5,"dy":5,"dz":5}}})"
        "\n");
    std::ostringstream out;
    server.RunStreamLoop(in, out);

    const std::string output = out.str();
    EXPECT_EQ(output.find("NOISY_LIBRARY_WARNING"), std::string::npos);
    const auto parsed = json::parse(output);
    EXPECT_EQ(parsed["id"].get<int>(), 1);
    EXPECT_FALSE(parsed["result"]["isError"].get<bool>());
}

TEST(ServicesTest, VoiceCommandRouterTwoTierAndCadVocabulary) {
    // Tier 1 deterministic local commands
    const auto undo = CommandRouter::Route("Undo!");
    EXPECT_EQ(undo.tier, RouteTier::FastPathLocal);
    EXPECT_EQ(undo.action, LocalAction::Undo);

    const auto top = CommandRouter::Route("Show top view");
    EXPECT_EQ(top.tier, RouteTier::FastPathLocal);
    EXPECT_EQ(top.action, LocalAction::ViewTop);

    const auto tablet = CommandRouter::Route("Switch to tablet mode");
    EXPECT_EQ(tablet.tier, RouteTier::FastPathLocal);
    EXPECT_EQ(tablet.action, LocalAction::SwitchTabletMode);

    const auto fillet = CommandRouter::Route("Fillet 2.5 mm");
    EXPECT_EQ(fillet.tier, RouteTier::FastPathLocal);
    EXPECT_EQ(fillet.action, LocalAction::FilletEdge);
    EXPECT_NEAR(fillet.numericValue, 2.5, 1.0e-6);

    const auto pull = CommandRouter::Route("Pull face 3 mm");
    EXPECT_EQ(pull.tier, RouteTier::FastPathLocal);
    EXPECT_EQ(pull.action, LocalAction::PushPullFace);
    EXPECT_NEAR(pull.numericValue, -3.0, 1.0e-6);

    // Tier 2 complex multi-step natural-language requests -> AI/MCP
    const auto complex = CommandRouter::Route(
        "Create a mounting bracket and then mesh it with Gmsh and run CalculiX");
    EXPECT_EQ(complex.tier, RouteTier::AiMcpAgent);

    // Wispr Flow CAD engineering vocabulary dictionary populated
    WisprFlowProvider wf;
    EXPECT_GE(wf.Vocabulary().size(), 15U);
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
#endif

#ifdef SPARK3D_HAS_CLOUD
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

TEST(ServicesTest, S3SigV4AndRemoteSolverClientProtocol) {
    using spark3d::services::cloud::RemoteSolverClient;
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

    EXPECT_EQ(RemoteSolverClient::BuildWebSocketLogUrl("https://solver.example.com/", "job-42"),
              "wss://solver.example.com/ws/jobs/job-42/logs");
    EXPECT_EQ(RemoteSolverClient::BuildWebSocketLogUrl("http://127.0.0.1:8080", "job-42"),
              "ws://127.0.0.1:8080/ws/jobs/job-42/logs");

    const auto health = RemoteSolverClient::ParseHealthJson(
        R"({"status":"ok","ccx":true,"simpleFoam":true})");
    EXPECT_TRUE(health.ok);
    EXPECT_TRUE(health.hasCalculix);
    EXPECT_TRUE(health.hasOpenFoam);

    const auto status = RemoteSolverClient::ParseJobStatusJson(
        R"({"id":"job-42","solver":"calculix","status":"completed","exit_code":0})");
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(status.jobId, "job-42");
    EXPECT_EQ(status.status, "completed");
    EXPECT_EQ(status.exitCode, 0);
}
#endif

} // namespace
