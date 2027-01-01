// The AI Chat's connection to a service, with a small server on this computer in place of the service.
#include "spark3d/services/ai/chat_client.hpp"

#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QTcpServer>
#include <QTcpSocket>

#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::services::ai;
using End = ChatReply::End;

/// Gives each request the next of the written answers, and keeps what was asked.
class FakeService {
public:
    explicit FakeService(std::deque<std::string> answers) : answers_(std::move(answers)) {
        server_.listen(QHostAddress::LocalHost);
        QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this]() {
            auto* socket = server_.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, said = QByteArray()]() mutable {
                said += socket->readAll();
                const auto head = said.indexOf("\r\n\r\n");
                if (head < 0 || said.size() < head + 4 + LengthIn(said.left(head))) {
                    return;
                }
                asked.push_back(std::exchange(said, {}).toStdString());
                if (answers_.empty()) {
                    return; // Silent, like a service that thinks
                }
                socket->write(QByteArray::fromStdString(answers_.front()));
                answers_.pop_front();
                socket->disconnectFromHost();
            });
        });
    }

    [[nodiscard]] std::string Address(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(server_.serverPort()) + path; }

    std::vector<std::string> asked;

private:
    static qsizetype LengthIn(const QByteArray& head) {
        for (const auto& line : head.split('\n')) {
            if (line.toLower().startsWith("content-length:")) {
                return line.mid(line.indexOf(':') + 1).trimmed().toLongLong();
            }
        }
        return 0;
    }

    std::deque<std::string> answers_;
    QTcpServer server_;
};

std::string Http(const std::string& status, const std::string& body, const std::string& headers = {}) {
    return "HTTP/1.1 " + status + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n" + headers + "\r\n" + body;
}

/// What a model on this computer streams
const std::string kAnswer =
    "{\"message\":{\"role\":\"assistant\",\"content\":\"Good \"},\"done\":false}\n"
    "{\"message\":{\"role\":\"assistant\",\"content\":\"day\"},\"done\":true,\"done_reason\":\"stop\"}\n";

class ChatClientTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        if (!QCoreApplication::instance()) {
            static int count = 1;
            static char name[] = "chat";
            static char* values[] = {name, nullptr};
            static QCoreApplication app(count, values);
        }
    }

    static LlmConfig Local(const FakeService& service) {
        LlmConfig config;
        config.provider = LlmProvider::Ollama;
        config.model = "some-model";
        config.endpointUrl = service.Address("/api/chat");
        return config;
    }
    static ChatRequest Question() {
        ChatRequest request;
        ChatTurn turn;
        turn.text = "Make a box";
        request.turns = {turn};
        return request;
    }
    static bool WaitFor(const std::function<bool()>& isDone, int milliseconds = 15000) {
        const QDeadlineTimer end(milliseconds);
        while (!isDone() && !end.hasExpired()) {
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents | QEventLoop::AllEvents, 20);
        }
        return isDone();
    }
    /// Asks and waits for the whole answer. `shown` is what the person saw as it arrived.
    ChatReply Ask(const LlmConfig& config) {
        HttpChatClient client(config);
        std::optional<ChatReply> out;
        ChatEvents events;
        events.text = [this](const std::string& text) { shown += text; };
        client.Send(Question(), events, [&](ChatReply reply) { out = std::move(reply); });
        EXPECT_FALSE(out) << "the answer never comes before Send returns";
        EXPECT_TRUE(WaitFor([&]() { return out.has_value(); }));
        return out.value_or(ChatReply{});
    }

    std::string shown;
};

} // namespace

TEST_F(ChatClientTest, AnAnswerArrivesAsItIsWritten) {
    FakeService service({Http("200 OK", kAnswer)});
    const auto reply = Ask(Local(service));
    EXPECT_EQ(reply.error, "");
    EXPECT_EQ(reply.turn.text, "Good day");
    EXPECT_EQ(shown, "Good day");
    ASSERT_EQ(service.asked.size(), 1U);
    EXPECT_TRUE(service.asked[0].starts_with("POST /api/chat ")) << service.asked[0];
    EXPECT_NE(service.asked[0].find("Make a box"), std::string::npos);
}

TEST_F(ChatClientTest, ABusyServiceIsAskedAgain) {
    FakeService service({Http("503 Busy", "{}"), Http("200 OK", kAnswer)});
    const auto reply = Ask(Local(service));
    EXPECT_EQ(reply.error, "");
    EXPECT_EQ(shown, "Good day");
    EXPECT_EQ(service.asked.size(), 2U);
}

TEST_F(ChatClientTest, TheReasonOfAFailureIsToldOnce) {
    // A wait that is too long is not waited for.
    FakeService service({Http("401 No", "{}"), Http("429 Slow down", R"({"error":{"message":"Limit of the day"}})", "Retry-After: 3600\r\n"),
                         Http("400 Bad", R"({"error":"Unknown model"})"), Http("418 Odd", "no JSON")});
    const auto config = Local(service);
    const auto key = Ask(config);
    EXPECT_EQ(key.end, End::Failed);
    EXPECT_NE(key.error.find("key was not accepted"), std::string::npos) << key.error;
    EXPECT_NE(Ask(config).error.find("Limit of the day"), std::string::npos);
    EXPECT_EQ(Ask(config).error, "Unknown model");
    EXPECT_NE(Ask(config).error.find("418"), std::string::npos);
    EXPECT_EQ(service.asked.size(), 4U);
    EXPECT_EQ(shown, "");
}

TEST_F(ChatClientTest, AnAnswerThatBreaksOffIsAFailure) {
    const std::string half = kAnswer.substr(0, kAnswer.find('\n') + 1);
    FakeService service({"HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n" + half});
    const auto reply = Ask(Local(service));
    EXPECT_EQ(reply.end, End::Failed);
    EXPECT_NE(reply.error.find("connection was lost"), std::string::npos) << reply.error;
    EXPECT_EQ(shown, "Good ");
}

TEST_F(ChatClientTest, AProgramThatIsNotRunningIsNamed) {
    LlmConfig config;
    {
        const FakeService gone({});
        config = Local(gone);
    }
    EXPECT_NE(Ask(config).error.find("Start it"), std::string::npos);
    config.provider = LlmProvider::OpenAI;
    EXPECT_NE(Ask(config).error.find("internet connection"), std::string::npos);
}

TEST_F(ChatClientTest, NothingIsSentWithoutAModelOrToAnUnsafeAddress) {
    FakeService service({});
    auto config = Local(service);
    config.model.clear();
    EXPECT_EQ(Ask(config).error, "No model is chosen");
    config = Local(service);
    config.apiKey = "TEST_KEY";
    config.endpointUrl = "http://service.example/api/chat";
    EXPECT_NE(Ask(config).error.find("https"), std::string::npos);
    EXPECT_TRUE(service.asked.empty());
}

TEST_F(ChatClientTest, AfterCancelNothingArrives) {
    FakeService service({});
    HttpChatClient client(Local(service));
    bool isDone = false;
    client.Send(Question(), {}, [&](const ChatReply&) { isDone = true; });
    ASSERT_TRUE(WaitFor([&]() { return !service.asked.empty(); }));
    client.Cancel();
    EXPECT_FALSE(WaitFor([&]() { return isDone; }, 200));
}

TEST_F(ChatClientTest, TheModelsOfAServiceAreListed) {
    FakeService service({Http("200 OK", R"({"models":[{"name":"small"},{"name":"large"}]})"), Http("200 OK", R"({"models":[]})"), Http("401 No", "{}")});
    const auto list = [&]() {
        HttpChatClient client(Local(service));
        std::optional<std::pair<std::vector<std::string>, std::string>> out;
        client.ListModels([&](const std::vector<std::string>& models, const std::string& error) { out.emplace(models, error); });
        EXPECT_TRUE(WaitFor([&]() { return out.has_value(); }));
        return out.value_or(std::pair<std::vector<std::string>, std::string>{});
    };
    const auto found = list();
    EXPECT_EQ(found.first, (std::vector<std::string>{"small", "large"}));
    EXPECT_EQ(found.second, "");
    EXPECT_EQ(list().second, "The service names no models");
    EXPECT_NE(list().second.find("key"), std::string::npos);
    EXPECT_TRUE(service.asked.at(0).starts_with("GET /api/tags ")) << service.asked[0];
}
