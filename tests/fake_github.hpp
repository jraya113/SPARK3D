#pragma once
// A release on GitHub that never leaves the computer, signed with a key of its own.
#include "spark3d/services/updates/signature.hpp"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QUrl>

#include <openssl/evp.h>

#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::tests {

class FakeReply final : public QNetworkReply {
public:
    FakeReply(const QNetworkRequest& request, const QByteArray* body, QObject* parent) : QNetworkReply(parent), body_(body ? *body : QByteArray()) {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, body ? 200 : 404);
        if (!body) {
            setError(ContentNotFoundError, QStringLiteral("not found"));
        }
        QTimer::singleShot(0, this, [this]() {
            if (!isFinished()) {
                emit readyRead();
                emit downloadProgress(body_.size(), body_.size());
                End();
            }
        });
    }
    void abort() override {
        if (!isFinished()) {
            setError(OperationCanceledError, QStringLiteral("stopped"));
            End();
        }
    }
    [[nodiscard]] qint64 bytesAvailable() const override { return body_.size() - at_ + QNetworkReply::bytesAvailable(); }
    [[nodiscard]] bool isSequential() const override { return true; }

protected:
    qint64 readData(char* data, qint64 most) override {
        const qint64 count = std::min(most, body_.size() - at_);
        if (count <= 0) {
            return -1;
        }
        std::memcpy(data, body_.constData() + at_, static_cast<std::size_t>(count));
        at_ += count;
        return count;
    }

private:
    void End() {
        if (!isFinished()) {
            setFinished(true);
            emit finished();
        }
    }
    QByteArray body_;
    qint64 at_ = 0;
};

class FakeGitHub final : public QNetworkAccessManager {
public:
    FakeGitHub() {
        EVP_PKEY* made = nullptr;
        const std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr), &EVP_PKEY_CTX_free);
        EVP_PKEY_keygen_init(context.get());
        EVP_PKEY_keygen(context.get(), &made);
        key_.reset(made);
    }

    /// The line that would be in release_key.pub
    [[nodiscard]] std::string PublicKey() const {
        std::vector<unsigned char> raw(32);
        std::size_t size = raw.size();
        EVP_PKEY_get_raw_public_key(key_.get(), raw.data(), &size);
        return Base64("Ed" + kId + std::string(raw.begin(), raw.end()));
    }
    /// In the format of minisign
    [[nodiscard]] std::string Sign(const std::string& content, const std::string& comment) const {
        const std::string hash = Hash(content);
        const std::string signature = Raw(hash);
        return "untrusted comment: test\n" + Base64("ED" + kId + signature) + "\ntrusted comment: " + comment + "\n" + Base64(Raw(signature + comment)) + "\n";
    }

    /// A release whose packages have these contents
    void Publish(const std::string& tag, const std::map<std::string, std::string>& packages, bool isSigned = true) {
        std::string sums;
        for (const auto& [name, content] : packages) {
            sums += QCryptographicHash::hash(QByteArray::fromStdString(content), QCryptographicHash::Sha256).toHex().toStdString() + "  " + name + "\n";
            Put(tag, name, content);
        }
        if (isSigned) {
            Put(tag, "SHA256SUMS", sums);
            Put(tag, "SHA256SUMS.minisig", Sign(sums, "Spark Designer " + tag));
        }
        QJsonArray assets;
        for (const auto& [name, content] : files_[tag]) {
            assets << QJsonObject{{"name", QString::fromStdString(name)}, {"size", static_cast<qint64>(content.size())}, {"browser_download_url", Address(tag, name)}};
        }
        releases_ << QJsonObject{{"tag_name", QString::fromStdString(tag)}, {"draft", false}, {"prerelease", tag.find('-') != std::string::npos},
                                 {"body", "**New:** things"}, {"assets", assets}};
    }
    /// Replaces a file without telling the list
    void Put(const std::string& tag, const std::string& name, const std::string& content) { files_[tag][name] = content; }

    std::vector<QNetworkRequest> asked;
    bool isOnline = true;

protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
        asked.push_back(request);
        if (isOnline && request.url().host() == QStringLiteral("api.github.com")) {
            const QByteArray list = QJsonDocument(releases_).toJson();
            return new FakeReply(request, &list, this);
        }
        for (const auto& [tag, files] : files_) {
            for (const auto& [name, content] : files) {
                if (isOnline && request.url() == QUrl(Address(tag, name))) {
                    const QByteArray body = QByteArray::fromStdString(content);
                    return new FakeReply(request, &body, this);
                }
            }
        }
        return new FakeReply(request, nullptr, this);
    }

private:
    struct Free {
        void operator()(EVP_PKEY* key) const { EVP_PKEY_free(key); }
    };
    static QString Address(const std::string& tag, const std::string& name) {
        return QStringLiteral("https://github.com/jraya113/SPARK3D/releases/download/") + QString::fromStdString(tag + "/" + name);
    }
    static std::string Base64(const std::string& bytes) { return QByteArray::fromStdString(bytes).toBase64().toStdString(); }
    static std::string Hash(const std::string& content) {
        std::vector<unsigned char> out(EVP_MAX_MD_SIZE);
        unsigned int size = 0;
        EVP_Digest(content.data(), content.size(), out.data(), &size, EVP_blake2b512(), nullptr);
        return std::string(out.begin(), out.begin() + size);
    }
    [[nodiscard]] std::string Raw(const std::string& message) const {
        const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
        std::vector<unsigned char> out(64);
        std::size_t size = out.size();
        EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, key_.get());
        EVP_DigestSign(context.get(), out.data(), &size, reinterpret_cast<const unsigned char*>(message.data()), message.size());
        return std::string(out.begin(), out.end());
    }

    inline static const std::string kId = "12345678";
    std::unique_ptr<EVP_PKEY, Free> key_;
    std::map<std::string, std::map<std::string, std::string>> files_;
    QJsonArray releases_;
};

} // namespace spark3d::tests
