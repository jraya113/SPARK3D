#pragma once

#include "spark3d/services/ai/chat_formats.hpp"

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class QNetworkReply;

namespace spark3d::services::ai {

/// Asks a model for its next answer.
class IChatClient {
public:
    virtual ~IChatClient() = default;
    /// Returns at once. `done` is called later, once, unless Cancel() came first.
    virtual void Send(const ChatRequest& request, ChatEvents events, std::function<void(ChatReply)> done) = 0;
    virtual void Cancel() = 0;
};

/// Over the network, in the thread that made it.
class HttpChatClient final : public QObject, public IChatClient {
public:
    explicit HttpChatClient(LlmConfig config, QObject* parent = nullptr);
    ~HttpChatClient() override;

    void Send(const ChatRequest& request, ChatEvents events, std::function<void(ChatReply)> done) override;
    void Cancel() override;

    /// The models of the provider, or why they cannot be read. It also shows whether the key is accepted.
    void ListModels(std::function<void(std::vector<std::string> models, std::string error)> done);

    /// Why a key or the document must not go to this address, or an empty text.
    [[nodiscard]] static std::string AddressProblem(const LlmConfig& config);

private:
    [[nodiscard]] QNetworkReply* Start(const ChatHttpRequest& request);
    void Attempt();
    void Finish(QNetworkReply* reply);
    [[nodiscard]] std::string ProblemOf(QNetworkReply& reply, const std::string& body) const;

    LlmConfig config_;
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> reply_;
    QTimer wait_; // Before another attempt
    ChatHttpRequest request_;
    ChatEvents events_;
    std::function<void(ChatReply)> done_;
    std::unique_ptr<ChatReader> reader_;
    std::string failure_; // The body of an answer that is an error
    int attempts_ = 0;
};

} // namespace spark3d::services::ai
