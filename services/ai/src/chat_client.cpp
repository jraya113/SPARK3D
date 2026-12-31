#include "spark3d/services/ai/chat_client.hpp"

#include <QHostAddress>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace spark3d::services::ai {

namespace {

using namespace std::chrono_literals;

constexpr int kMostAttempts = 3;
constexpr auto kLongestWait = 60s;
constexpr auto kSilence = 10min; // A model can think for long, and one on this computer has to be loaded first.
constexpr std::array kBusy{429, 500, 502, 503, 529};

int StatusOf(const QNetworkReply& reply) {
    return reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

} // namespace

HttpChatClient::HttpChatClient(LlmConfig config, QObject* parent) : QObject(parent), config_(std::move(config)) {
    wait_.setSingleShot(true);
    connect(&wait_, &QTimer::timeout, this, [this]() { Attempt(); });
}

HttpChatClient::~HttpChatClient() {
    Cancel();
}

std::string HttpChatClient::AddressProblem(const LlmConfig& config) {
    const QUrl url(QString::fromStdString(HttpLlmClient::ResolveEndpoint(config)));
    const QString host = url.host().toLower();
    if (!url.isValid() || host.isEmpty() || (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http"))) {
        return "The address is not a web address";
    }
    if (!config.apiKey.empty() && url.scheme() != QLatin1String("https") && host != QLatin1String("localhost") && !QHostAddress(host).isLoopback()) {
        return "The key is only sent to addresses with https, or to this computer";
    }
    return {};
}

QNetworkReply* HttpChatClient::Start(const ChatHttpRequest& request) {
    QNetworkRequest made{QUrl(QString::fromStdString(request.url))};
    // Never forward the key or the document to another server.
    made.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    made.setTransferTimeout(kSilence);
    for (const auto& [name, value] : request.headers) {
        made.setRawHeader(QByteArray::fromStdString(name), QByteArray::fromStdString(value));
    }
    if (request.body.empty()) {
        return network_.get(made);
    }
    made.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    return network_.post(made, QByteArray::fromStdString(request.body));
}

void HttpChatClient::Send(const ChatRequest& request, ChatEvents events, std::function<void(ChatReply)> done) {
    Cancel();
    events_ = std::move(events);
    done_ = std::move(done);
    std::string problem = AddressProblem(config_);
    if (problem.empty() && config_.model.empty() && config_.provider != LlmProvider::LlamaCpp) {
        problem = "No model is chosen";
    }
    if (!problem.empty()) {
        QMetaObject::invokeMethod(this, [this, problem]() {
            if (done_) {
                ChatReply reply;
                reply.error = problem;
                std::exchange(done_, {})(std::move(reply));
            } }, Qt::QueuedConnection);
        return;
    }
    request_ = MakeChatRequest(config_, request);
    attempts_ = 0;
    Attempt();
}

void HttpChatClient::Attempt() {
    ++attempts_;
    failure_.clear();
    reader_ = ChatReader::Make(config_, events_);
    auto* reply = Start(request_);
    reply_ = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply]() {
        const auto piece = reply->readAll();
        if (StatusOf(*reply) == 200) {
            reader_->Feed(std::string_view(piece.constData(), static_cast<std::size_t>(piece.size())));
        } else {
            failure_ += piece.toStdString();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { Finish(reply); });
}

void HttpChatClient::Finish(QNetworkReply* reply) {
    reply->deleteLater();
    reply_ = nullptr;
    const int status = StatusOf(*reply);
    if (std::find(kBusy.begin(), kBusy.end(), status) != kBusy.end() && attempts_ < kMostAttempts) {
        const std::chrono::seconds asked(reply->rawHeader("retry-after").toInt());
        const std::chrono::seconds wait = std::max<std::chrono::seconds>(asked, attempts_ * 4s);
        if (wait <= kLongestWait) {
            wait_.start(wait);
            return;
        }
    }
    auto answer = reader_->Finish();
    if (status != 200) {
        answer = {};
        answer.error = ProblemOf(*reply, failure_);
    } else if (reply->error() != QNetworkReply::NoError && answer.end == ChatReply::End::Failed) {
        answer.error = "The connection was lost in the middle of the answer";
    }
    reader_.reset();
    std::exchange(done_, {})(std::move(answer));
}

std::string HttpChatClient::ProblemOf(QNetworkReply& reply, const std::string& body) const {
    const bool isLocal = config_.provider == LlmProvider::Ollama || config_.provider == LlmProvider::LlamaCpp;
    const std::string said = ReadErrorText(body);
    switch (const int status = StatusOf(reply); status) {
    case 0:
        return isLocal ? "The program that runs the model does not answer. Start it, and check the address in the settings of the chat"
                       : "No connection to the AI service. Check the internet connection";
    case 401:
        return "The key was not accepted. Check it in the settings of the chat";
    case 429:
        return "The limit of this key is reached for now. Try again in a minute" + (said.empty() ? std::string() : ": " + said);
    default:
        return said.empty() ? "The AI service answered with error " + std::to_string(status) : said;
    }
}

void HttpChatClient::Cancel() {
    wait_.stop();
    done_ = {};
    events_ = {};
    reader_.reset();
    if (auto* reply = reply_.data()) {
        reply_ = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void HttpChatClient::ListModels(std::function<void(std::vector<std::string>, std::string)> done) {
    if (const auto problem = AddressProblem(config_); !problem.empty()) {
        done({}, problem);
        return;
    }
    auto* reply = Start(MakeModelListRequest(config_));
    connect(reply, &QNetworkReply::finished, this, [this, reply, done = std::move(done)]() {
        reply->deleteLater();
        const std::string body = reply->readAll().toStdString();
        if (StatusOf(*reply) != 200) {
            done({}, ProblemOf(*reply, body));
            return;
        }
        auto models = ReadModelList(config_.provider, body);
        done(models, models.empty() ? "The service names no models" : "");
    });
}

} // namespace spark3d::services::ai
