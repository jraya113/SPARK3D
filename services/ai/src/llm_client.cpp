#include "spark3d/services/ai/llm_client.hpp"

#include <QByteArray>
#include <QEventLoop>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include <nlohmann/json.hpp>

namespace spark3d::services::ai {

namespace {
using json = nlohmann::json;

/// API keys may travel over TLS, or in clear text to this computer only.
bool MaySendKeyTo(const QUrl& url) {
    const QString host = url.host().toLower();
    return url.scheme().toLower() == QLatin1String("https") || host == QLatin1String("localhost") ||
           QHostAddress(host).isLoopback();
}

} // namespace

HttpLlmClient::HttpLlmClient(LlmConfig config)
    : config_(std::move(config)) {}

std::string HttpLlmClient::ResolveEndpoint(const LlmConfig& config) {
    if (!config.endpointUrl.empty()) {
        return config.endpointUrl;
    }
    switch (config.provider) {
    case LlmProvider::Gemini:
        return "https://generativelanguage.googleapis.com/v1beta/models/" +
               QByteArray::fromStdString(config.model).toPercentEncoding().toStdString() +
               ":generateContent";
    case LlmProvider::Claude:
        return "https://api.anthropic.com/v1/messages";
    case LlmProvider::OpenAI:
        return "https://api.openai.com/v1/chat/completions";
    case LlmProvider::Ollama:
        return "http://127.0.0.1:11434/api/chat";
    case LlmProvider::LlamaCpp:
        return "http://127.0.0.1:8080/v1/chat/completions";
    }
    return "http://127.0.0.1:11434/api/chat";
}

std::string HttpLlmClient::BuildRequestPayload(
    const LlmConfig& config,
    const std::vector<ChatMessage>& messages,
    const std::string& systemPrompt) {
    json payload;
    switch (config.provider) {
    case LlmProvider::Gemini: {
        json contents = json::array();
        for (const auto& m : messages) {
            contents.push_back({
                {"role", m.role == "assistant" ? "model" : "user"},
                {"parts", json::array({{{"text", m.content}}})},
            });
        }
        payload["contents"] = contents;
        if (!systemPrompt.empty()) {
            payload["systemInstruction"] = {
                {"parts", json::array({{{"text", systemPrompt}}})},
            };
        }
        break;
    }
    case LlmProvider::Claude: {
        payload["model"] = config.model;
        payload["max_tokens"] = config.maxTokens;
        if (!systemPrompt.empty()) {
            payload["system"] = systemPrompt;
        }
        json msgs = json::array();
        for (const auto& m : messages) {
            msgs.push_back({{"role", m.role}, {"content", m.content}});
        }
        payload["messages"] = msgs;
        break;
    }
    case LlmProvider::OpenAI:
    case LlmProvider::LlamaCpp: {
        payload["model"] = config.model;
        json msgs = json::array();
        if (!systemPrompt.empty()) {
            msgs.push_back({{"role", "system"}, {"content", systemPrompt}});
        }
        for (const auto& m : messages) {
            msgs.push_back({{"role", m.role}, {"content", m.content}});
        }
        payload["messages"] = msgs;
        break;
    }
    case LlmProvider::Ollama: {
        payload["model"] = config.model;
        payload["stream"] = false;
        json msgs = json::array();
        if (!systemPrompt.empty()) {
            msgs.push_back({{"role", "system"}, {"content", systemPrompt}});
        }
        for (const auto& m : messages) {
            msgs.push_back({{"role", m.role}, {"content", m.content}});
        }
        payload["messages"] = msgs;
        break;
    }
    }
    return payload.dump();
}

LlmResponse HttpLlmClient::ParseResponsePayload(LlmProvider provider, const std::string& body) {
    LlmResponse out;
    out.rawJson = body;
    const json j = json::parse(body, nullptr, false);
    if (j.is_discarded()) {
        out.error = "Failed to parse LLM JSON response";
        return out;
    }
    try {
        switch (provider) {
        case LlmProvider::Gemini:
            out.text = j.at("candidates").at(0).at("content").at("parts").at(0).at("text").get<std::string>();
            break;
        case LlmProvider::Claude:
            out.text = j.at("content").at(0).at("text").get<std::string>();
            break;
        case LlmProvider::OpenAI:
        case LlmProvider::LlamaCpp:
            out.text = j.at("choices").at(0).at("message").at("content").get<std::string>();
            break;
        case LlmProvider::Ollama:
            out.text = j.at("message").at("content").get<std::string>();
            break;
        }
        out.ok = true;
    } catch (const std::exception& ex) {
        out.error = std::string("Unexpected LLM response schema: ") + ex.what();
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> HttpLlmClient::BuildAuthHeaders(const LlmConfig& config) {
    std::vector<std::pair<std::string, std::string>> headers;
    if (config.provider == LlmProvider::Claude) {
        headers.emplace_back("anthropic-version", "2023-06-01");
    }
    if (config.apiKey.empty()) {
        return headers;
    }
    switch (config.provider) {
    case LlmProvider::Gemini:
        headers.emplace_back("x-goog-api-key", config.apiKey);
        break;
    case LlmProvider::Claude:
        headers.emplace_back("x-api-key", config.apiKey);
        break;
    case LlmProvider::OpenAI:
        headers.emplace_back("Authorization", "Bearer " + config.apiKey);
        break;
    case LlmProvider::Ollama:
    case LlmProvider::LlamaCpp:
        break;
    }
    return headers;
}

LlmResponse HttpLlmClient::Complete(
    const std::vector<ChatMessage>& messages,
    const std::string& systemPrompt) {
    LlmResponse res;
    // llama.cpp serves the one model it was started with, so only the others need a name.
    if (config_.model.empty() && config_.provider != LlmProvider::LlamaCpp) {
        res.error = "No model is set for this LLM provider";
        return res;
    }
    const QUrl url(QString::fromStdString(ResolveEndpoint(config_)));
    if (!config_.apiKey.empty() && !MaySendKeyTo(url)) {
        res.error = "Refusing to send the API key to " + url.host().toStdString() + " without https";
        return res;
    }
    const std::string body = BuildRequestPayload(config_, messages, systemPrompt);

    QNetworkAccessManager mgr;
    QNetworkRequest req{url};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    // Never forward the key to another server.
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    for (const auto& [name, value] : BuildAuthHeaders(config_)) {
        req.setRawHeader(QByteArray::fromStdString(name), QByteArray::fromStdString(value));
    }

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QNetworkReply* reply = mgr.post(req, QByteArray::fromStdString(body));

    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(config_.timeoutMs);
    loop.exec();

    if (!reply->isFinished()) {
        reply->abort();
        res.error = "LLM request timed out";
    } else if (reply->error() != QNetworkReply::NoError) {
        res.error = reply->errorString().toStdString();
    } else {
        res = ParseResponsePayload(config_.provider, reply->readAll().toStdString());
    }
    reply->deleteLater();
    return res;
}

} // namespace spark3d::services::ai
