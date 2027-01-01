// The AI Chat without its window: what is sent to the services, how their streams are read, and the conversation.
#include "spark3d/services/ai/chat_client.hpp"
#include "spark3d/services/ai/chat_formats.hpp"
#include "spark3d/services/ai/chat_session.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::services::ai;
using json = nlohmann::json;
using End = ChatReply::End;

LlmConfig For(LlmProvider provider, const std::string& model = "some-model") {
    LlmConfig config;
    config.provider = provider;
    config.model = model;
    config.apiKey = "TEST_KEY";
    return config;
}

ChatRequest WithATool() {
    ChatRequest request;
    request.system = "Be brief";
    request.tools = {{"look", "Looks", R"({"type":"object","properties":{}})", true}, {"rare", "Seldom needed", R"({"type":"object","properties":{}})", false}};
    ChatTurn question;
    question.text = "Make a box";
    ChatTurn answer;
    answer.role = ChatTurn::Role::Assistant;
    answer.calls = {{"c1", "look", "{\"view\":\"top\"}"}};
    ChatTurn results;
    results.role = ChatTurn::Role::Tools;
    results.results = {{"c1", "look", "", "UE5H", true}};
    request.turns = {question, answer, results};
    return request;
}

/// The stream in pieces of `size` bytes, as a network cuts it.
ChatReply Read(const LlmConfig& config, const std::string& stream, std::size_t size, std::string* shown = nullptr) {
    ChatEvents events;
    events.text = [shown](const std::string& text) {
        if (shown) {
            *shown += text;
        }
    };
    const auto reader = ChatReader::Make(config, events);
    for (std::size_t at = 0; at < stream.size(); at += size) {
        reader->Feed(std::string_view(stream).substr(at, size));
    }
    return reader->Finish();
}

const std::string kClaudeStream =
    "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"usage\":{\"input_tokens\":10,\"cache_read_input_tokens\":90,\"output_tokens\":1}}}\n\n"
    "event: ping\ndata: {\"type\":\"ping\"}\n\n"
    "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"\"}}\n\n"
    "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"abc\"}}\n\n"
    "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
    "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
    "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"One \"}}\n\n"
    "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"moment \xC3\xA4\"}}\n\n"
    "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
    "data: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"tool_use\",\"id\":\"t1\",\"name\":\"look\",\"input\":{}}}\n\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"view\\\":\"}}\n\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"\\\"top\\\"}\"}}\n\n"
    "data: {\"type\":\"content_block_stop\",\"index\":2}\n\n"
    "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":25}}\n\n"
    "data: {\"type\":\"message_stop\"}\n\n";

/// Answers what the test has written down.
class FakeClient final : public IChatClient {
public:
    explicit FakeClient(std::deque<ChatReply>& replies, std::vector<ChatRequest>& requests) : replies_(replies), requests_(requests) {}
    void Send(const ChatRequest& request, ChatEvents events, std::function<void(ChatReply)> done) override {
        requests_.push_back(request);
        if (replies_.empty()) {
            return; // Never answers
        }
        auto reply = std::move(replies_.front());
        replies_.pop_front();
        if (events.text && !reply.turn.text.empty()) {
            events.text(reply.turn.text);
        }
        done(std::move(reply));
    }
    void Cancel() override {}

private:
    std::deque<ChatReply>& replies_;
    std::vector<ChatRequest>& requests_;
};

ChatReply Says(const std::string& text) {
    ChatReply reply;
    reply.end = End::Finished;
    reply.turn.role = ChatTurn::Role::Assistant;
    reply.turn.text = text;
    return reply;
}

ChatReply Calls(std::vector<ChatToolCall> calls) {
    ChatReply reply;
    reply.end = End::WantsTools;
    reply.turn.role = ChatTurn::Role::Assistant;
    reply.turn.calls = std::move(calls);
    return reply;
}

class ChatSessionTest : public ::testing::Test {
protected:
    std::deque<ChatReply> replies;
    std::vector<ChatRequest> requests;
    std::vector<std::string> used;
    std::vector<std::pair<ChatSession::Outcome, std::string>> ends;
    std::function<void(ChatToolResult)> waiting; // Set when tools are slow
    bool isSlow = false;
    ChatSession session{"System", {{"b", "", "{}", true}, {"a", "", "{}", true}},
                        [this](const ChatToolCall& call, std::function<void(ChatToolResult)> done) {
                            used.push_back(call.name);
                            if (isSlow) {
                                waiting = std::move(done);
                            } else {
                                done({{}, {}, "ok", {}, true});
                            }
                        },
                        {{}, {}, {}, [this](ChatSession::Outcome outcome, const std::string& problem) { ends.emplace_back(outcome, problem); }}};

    void SetUp() override { session.SetClient(std::make_unique<FakeClient>(replies, requests)); }
};

} // namespace

TEST(ChatFormatsTest, ClaudeGetsToolsAndPictures) {
    const auto made = MakeChatRequest(For(LlmProvider::Claude, "claude-opus-5-6"), WithATool());
    EXPECT_EQ(made.url, "https://api.anthropic.com/v1/messages");
    EXPECT_EQ(made.body.find("TEST_KEY"), std::string::npos);
    const auto body = json::parse(made.body);
    EXPECT_TRUE(body["stream"].get<bool>());
    ASSERT_EQ(body["messages"].size(), 3U);
    EXPECT_EQ(body["messages"][1]["content"][0]["input"]["view"], "top");
    const auto& result = body["messages"][2]["content"][0];
    EXPECT_EQ(result["tool_use_id"], "c1");
    EXPECT_EQ(result["content"][0]["source"]["data"], "UE5H");
    // The seldom used tool is only looked up when it is needed.
    ASSERT_EQ(body["tools"].size(), 3U);
    EXPECT_FALSE(body["tools"][1].contains("defer_loading"));
    EXPECT_TRUE(body["tools"][2]["defer_loading"].get<bool>());
    // Older models know none of this.
    const auto older = json::parse(MakeChatRequest(For(LlmProvider::Claude, "claude-haiku-4-5"), WithATool()).body);
    EXPECT_EQ(older["tools"].size(), 2U);
    EXPECT_FALSE(older.contains("thinking"));
}

TEST(ChatFormatsTest, OtherServicesGetTheSameConversation) {
    const auto openAi = json::parse(MakeChatRequest(For(LlmProvider::OpenAI), WithATool()).body);
    ASSERT_EQ(openAi["messages"].size(), 5U) << "system, question, answer, result, picture";
    EXPECT_EQ(openAi["messages"][3]["tool_call_id"], "c1");
    EXPECT_EQ(openAi["messages"][4]["content"][1]["image_url"]["url"], "data:image/png;base64,UE5H");

    const auto gemini = MakeChatRequest(For(LlmProvider::Gemini), WithATool());
    EXPECT_NE(gemini.url.find(":streamGenerateContent?alt=sse"), std::string::npos);
    EXPECT_EQ(gemini.url.find("TEST_KEY"), std::string::npos);
    const auto contents = json::parse(gemini.body)["contents"];
    EXPECT_EQ(contents[1]["parts"][0]["functionCall"]["args"]["view"], "top");
    EXPECT_EQ(contents[2]["parts"][0]["functionResponse"]["name"], "look");

    const auto ollama = json::parse(MakeChatRequest(For(LlmProvider::Ollama), WithATool()).body);
    EXPECT_EQ(ollama["messages"][3]["tool_name"], "look");
    EXPECT_EQ(ollama["messages"][3]["images"][0], "UE5H");
}

TEST(ChatFormatsTest, AStreamCanBeCutAnywhere) {
    const auto config = For(LlmProvider::Claude, "claude-opus-5-6");
    for (const std::size_t size : {1U, 7U, 100U, 100000U}) {
        std::string shown;
        const auto reply = Read(config, kClaudeStream, size, &shown);
        EXPECT_EQ(reply.end, End::WantsTools) << reply.error;
        EXPECT_EQ(shown, "One moment \xC3\xA4");
        ASSERT_EQ(reply.turn.calls.size(), 1U);
        EXPECT_EQ(reply.turn.calls[0].arguments, R"({"view":"top"})");
        EXPECT_EQ(reply.inputTokens, 100);
        EXPECT_EQ(reply.outputTokens, 25);
        // The hidden reasoning goes back unchanged, but only to the same model.
        ChatRequest next;
        next.turns = {reply.turn};
        EXPECT_EQ(json::parse(MakeChatRequest(config, next).body)["messages"][0]["content"][0]["signature"], "abc");
        const auto other = json::parse(MakeChatRequest(For(LlmProvider::Claude, "claude-sonnet-5-6"), next).body);
        EXPECT_EQ(other["messages"][0]["content"][0]["type"], "text");
    }
}

TEST(ChatFormatsTest, OtherStreamsAreRead) {
    const auto openAi = Read(For(LlmProvider::OpenAI),
                             "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"x\",\"function\":{\"name\":\"look\",\"arguments\":\"\"}}]}}]}\n\n"
                             "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"{}\"}}]}}]}\n\n"
                             "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\ndata: [DONE]\n\n",
                             9);
    EXPECT_EQ(openAi.end, End::WantsTools) << openAi.error;
    ASSERT_EQ(openAi.turn.calls.size(), 1U);
    EXPECT_EQ(openAi.turn.calls[0].id, "x");

    const auto gemini = Read(For(LlmProvider::Gemini),
                             "data: {\"candidates\":[{\"content\":{\"parts\":[{\"functionCall\":{\"name\":\"look\",\"args\":{\"view\":\"top\"}},\"thoughtSignature\":\"s\"}]},\"finishReason\":\"STOP\"}]}\r\n\r\n", 11);
    EXPECT_EQ(gemini.end, End::WantsTools) << gemini.error;
    EXPECT_NE(gemini.turn.raw.find("thoughtSignature"), std::string::npos);

    const auto ollama = Read(For(LlmProvider::Ollama), "{\"message\":{\"content\":\"Hel\"},\"done\":false}\n{\"message\":{\"content\":\"lo\"},\"done\":true,\"done_reason\":\"stop\"}", 5);
    EXPECT_EQ(ollama.end, End::Finished) << ollama.error;
    EXPECT_EQ(ollama.turn.text, "Hello");
}

TEST(ChatFormatsTest, ABrokenStreamIsAFailure) {
    const auto config = For(LlmProvider::Claude, "claude-opus-5-6");
    EXPECT_EQ(Read(config, kClaudeStream.substr(0, 700), 50).end, End::Failed);
    const auto error = Read(config, "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n", 50);
    EXPECT_EQ(error.end, End::Failed);
    EXPECT_EQ(error.error, "Overloaded");
    EXPECT_EQ(Read(config, "data: {\"type\":\"content_block_delta\"}\n\n", 50).end, End::Failed);
}

TEST(ChatFormatsTest, ModelsAreListed) {
    EXPECT_EQ(MakeModelListRequest(For(LlmProvider::Claude)).url, "https://api.anthropic.com/v1/models?limit=100");
    EXPECT_EQ(MakeModelListRequest(For(LlmProvider::Ollama)).url, "http://127.0.0.1:11434/api/tags");
    EXPECT_EQ(MakeModelListRequest(For(LlmProvider::OpenAI)).url, "https://api.openai.com/v1/models");
    EXPECT_EQ(ReadModelList(LlmProvider::Claude, R"({"data":[{"id":"a"},{"id":"b"}]})"), (std::vector<std::string>{"a", "b"}));
    EXPECT_EQ(ReadModelList(LlmProvider::Gemini, R"({"models":[{"name":"models/x","supportedGenerationMethods":["generateContent"]},{"name":"models/y"}]})"), std::vector<std::string>{"x"});
    EXPECT_TRUE(ReadModelList(LlmProvider::Ollama, "nonsense").empty());
}

TEST(ChatFormatsTest, AKeyGoesOnlyToSafeAddresses) {
    auto config = For(LlmProvider::OpenAI);
    EXPECT_EQ(HttpChatClient::AddressProblem(config), "");
    config.endpointUrl = "http://192.168.1.5:8000/v1/chat/completions";
    EXPECT_NE(HttpChatClient::AddressProblem(config), "");
    config.apiKey.clear();
    EXPECT_EQ(HttpChatClient::AddressProblem(config), "");
    config.endpointUrl = "file:///etc/passwd";
    EXPECT_NE(HttpChatClient::AddressProblem(config), "");
}

TEST_F(ChatSessionTest, ToolsRunUntilTheAnswer) {
    replies = {Calls({{"1", "a", "{}"}, {"2", "b", "{}"}}), Says("Done")};
    session.Ask("Go");
    EXPECT_FALSE(session.IsBusy());
    EXPECT_EQ(used, (std::vector<std::string>{"a", "b"}));
    ASSERT_EQ(requests.size(), 2U);
    EXPECT_EQ(requests[0].tools[0].name, "a") << "always in the same order";
    EXPECT_EQ(requests[1].turns.back().results.size(), 2U);
    EXPECT_EQ(requests[1].turns.back().results[1].callId, "2");
    ASSERT_EQ(ends.size(), 1U);
    EXPECT_EQ(ends[0].first, ChatSession::Outcome::Done);
}

TEST_F(ChatSessionTest, StopAnswersEveryCall) {
    isSlow = true;
    replies = {Calls({{"1", "a", "{}"}, {"2", "b", "{}"}})};
    session.Ask("Go");
    EXPECT_TRUE(session.IsBusy());
    session.Stop();
    EXPECT_EQ(ends.back().first, ChatSession::Outcome::Stopped);
    ASSERT_EQ(session.Turns().back().results.size(), 2U);
    EXPECT_FALSE(session.Turns().back().results[0].ok);
    waiting({{}, {}, "late", {}, true}); // Nobody waits for it any more.
    EXPECT_EQ(session.Turns().back().results.size(), 2U);
    EXPECT_EQ(used.size(), 1U);
    // The conversation goes on.
    isSlow = false;
    replies = {Says("Fine")};
    session.Ask("Something else");
    EXPECT_EQ(ends.back().first, ChatSession::Outcome::Done);
}

TEST_F(ChatSessionTest, AQuestionThatFailedIsDropped) {
    ChatReply failed;
    failed.error = "No connection";
    replies = {failed, Says("Hello")};
    session.Ask("First");
    EXPECT_EQ(ends.back(), std::pair(ChatSession::Outcome::Failed, std::string("No connection")));
    EXPECT_TRUE(session.IsQuestionDropped());
    EXPECT_TRUE(session.Turns().empty());
    session.Ask("Second");
    ASSERT_EQ(requests.back().turns.size(), 1U);
    EXPECT_EQ(requests.back().turns[0].text, "Second");
}

TEST_F(ChatSessionTest, ACutOffCallIsNotRun) {
    auto cut = Calls({{"1", "a", "{}"}});
    cut.end = End::TooLong;
    replies = {cut, Says("Smaller now")};
    session.Ask("Go");
    EXPECT_TRUE(used.empty());
    EXPECT_EQ(ends.back().first, ChatSession::Outcome::Done);
}

TEST_F(ChatSessionTest, ItDoesNotGoOnForever) {
    for (int i = 0; i < 200; ++i) {
        replies.push_back(Calls({{"1", "a", "{}"}}));
    }
    session.Ask("Go");
    EXPECT_EQ(ends.back().first, ChatSession::Outcome::Failed);
    EXPECT_EQ(used.size(), 80U);
}
