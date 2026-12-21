#include "spark3d/services/ai/llm_client.hpp"

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include <nlohmann/json.hpp>

namespace spark3d::services::ai {

namespace {
using json = nlohmann::json;
}

HttpLlmClient::HttpLlmClient(LlmConfig config)
    : config_(std::move(config)) {}

std::string HttpLlmClient::ResolveEndpoint(const LlmConfig& config) {
    if (!config.endpointUrl.empty()) {
        return config.endpointUrl;
    }
    const std::string model = config.model.empty() ? "gemini-2.5-flash" : config.model;
    switch (config.provider) {
    case LlmProvider::Gemini:
        return "https://generativelanguage.googleapis.com/v1beta/models/" + model +
               ":generateContent?key=" + config.apiKey;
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
        payload["model"] = config.model.empty() ? "claude-sonnet-4-20250514" : config.model;
        payload["max_tokens"] = 1024;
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
        payload["model"] = config.model.empty() ? "gpt-4.1-mini" : config.model;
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
        payload["model"] = config.model.empty() ? "qwen2.5:14b" : config.model;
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

LlmResponse HttpLlmClient::Complete(
    const std::vector<ChatMessage>& messages,
    const std::string& systemPrompt) {
    const std::string url = ResolveEndpoint(config_);
    const std::string body = BuildRequestPayload(config_, messages, systemPrompt);

    QNetworkAccessManager mgr;
    QNetworkRequest req{QUrl(QString::fromStdString(url))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));

    if (config_.provider == LlmProvider::Claude) {
        req.setRawHeader("x-api-key", QByteArray::fromStdString(config_.apiKey));
        req.setRawHeader("anthropic-version", "2023-06-01");
    } else if (config_.provider == LlmProvider::OpenAI && !config_.apiKey.empty()) {
        req.setRawHeader("Authorization", QByteArray::fromStdString("Bearer " + config_.apiKey));
    }

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QNetworkReply* reply = mgr.post(req, QByteArray::fromStdString(body));

    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(config_.timeoutMs);
    loop.exec();

    LlmResponse res;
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
