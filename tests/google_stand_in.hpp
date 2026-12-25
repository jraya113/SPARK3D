#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QMap>
#include <QMutex>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTime>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::test {

/// Answers like Google's sign-in and Google Drive, on this computer and on a thread of its own.
class GoogleStandIn {
public:
    struct File {
        nlohmann::json about;
        QByteArray contents;
    };
    struct Request {
        QByteArray method;
        QString path;
        QMap<QString, QString> query;
        QMap<QByteArray, QByteArray> headers;
        QByteArray body;
    };
    struct Answer {
        int status = 200;
        QByteArray body;
        QByteArray header; // One more, with its line end
    };
    enum class Trouble { None, LostRequest, LostAnswer, Busy };

    GoogleStandIn() {
        server_ = new QTcpServer;
        server_->listen(QHostAddress::LocalHost);
        port_ = server_->serverPort();
        server_->moveToThread(&thread_);
        QObject::connect(&thread_, &QThread::finished, server_, &QObject::deleteLater);
        QObject::connect(server_, &QTcpServer::newConnection, server_, [this]() {
            while (auto* socket = server_->nextPendingConnection()) {
                auto received = std::make_shared<QByteArray>();
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, received]() {
                    *received += socket->readAll();
                    Take(*socket, *received);
                });
            }
        });
        thread_.start();
    }
    ~GoogleStandIn() {
        thread_.quit();
        thread_.wait();
    }

    [[nodiscard]] QString Address() const { return QStringLiteral("http://127.0.0.1:%1").arg(port_); }

    /// Decides for each request whether something goes wrong. Called on the thread of the stand-in.
    void SetTrouble(std::function<Trouble(const Request&)> trouble) {
        const QMutexLocker lock(&guard_);
        trouble_ = std::move(trouble);
    }
    /// From now on the access that was given out no longer works, or not even the lasting sign-in.
    void EndAccess(bool forGood = false) {
        const QMutexLocker lock(&guard_);
        ++access_;
        signedIn_ = !forGood;
    }
    /// The user types the code, and allows it or not.
    void AnswerCode(bool allow) {
        const QMutexLocker lock(&guard_);
        codeAnswer_ = allow ? "allowed" : "access_denied";
    }
    [[nodiscard]] std::map<std::string, File> Files() const {
        const QMutexLocker lock(&guard_);
        return files_;
    }
    void Change(const std::function<void(std::map<std::string, File>&)>& change) {
        const QMutexLocker lock(&guard_);
        change(files_);
    }
    [[nodiscard]] int Requests() const {
        const QMutexLocker lock(&guard_);
        return requests_;
    }
    /// Files with this label.
    [[nodiscard]] int Count(const std::string& label, const std::string& value) const {
        int count = 0;
        for (const auto& [id, file] : Files()) {
            count += HasLabel(file, label, value) ? 1 : 0;
        }
        return count;
    }

    /// What the web browser does when the user allows everything: the address it is sent to.
    static QUrl Allow(const QUrl& page, const QString& code = QStringLiteral("4/the code")) {
        const QUrlQuery asked(page);
        QUrl back(asked.queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded));
        back.setPath(QStringLiteral("/"));
        back.setQuery(QStringLiteral("state=%1&code=%2")
                          .arg(asked.queryItemValue(QStringLiteral("state")), QString::fromLatin1(QUrl::toPercentEncoding(code))));
        return back;
    }

private:
    static bool HasLabel(const File& file, const std::string& label, const std::string& value) {
        const auto labels = file.about.value("appProperties", nlohmann::json::object());
        return labels.value(label, std::string()) == value;
    }

    void Take(QTcpSocket& socket, QByteArray& received) {
        const auto end = received.indexOf("\r\n\r\n");
        if (end < 0) {
            return;
        }
        Request request;
        const auto lines = received.left(end).split('\n');
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const auto colon = lines[i].indexOf(':');
            request.headers[lines[i].left(colon).trimmed().toLower()] = lines[i].mid(colon + 1).trimmed();
        }
        const auto size = request.headers.value("content-length").toLongLong();
        if (received.size() < end + 4 + size) {
            return;
        }
        request.body = received.mid(end + 4, size);
        received.remove(0, end + 4 + size);
        const auto words = lines[0].split(' ');
        request.method = words[0];
        const QUrl url = QUrl::fromEncoded(words.value(1));
        request.path = url.path();
        for (const auto& [name, value] : QUrlQuery(url).queryItems(QUrl::FullyDecoded)) {
            request.query[name] = value;
        }
        const QMutexLocker lock(&guard_);
        ++requests_;
        const Trouble trouble = trouble_ ? trouble_(request) : Trouble::None;
        if (trouble == Trouble::LostRequest) {
            socket.abort();
            return;
        }
        const Answer answer = trouble == Trouble::Busy ? Error(503, "backendError") : Do(request);
        if (trouble == Trouble::LostAnswer) {
            socket.abort();
            return;
        }
        socket.write("HTTP/1.1 " + QByteArray::number(answer.status) + " Answer\r\nContent-Type: application/json\r\n" + answer.header +
                     "Content-Length: " + QByteArray::number(answer.body.size()) + "\r\n\r\n" + answer.body);
    }

    static Answer Error(int status, const std::string& reason) {
        return {status, QByteArray::fromStdString(nlohmann::json{{"error", {{"message", "It is " + reason}, {"errors", {{{"reason", reason}}}}}}}.dump()), {}};
    }
    static Answer Json(const nlohmann::json& body) { return {200, QByteArray::fromStdString(body.dump()), {}}; }

    std::string NewId() { return "id_" + run_ + "-" + std::to_string(++ids_); }

    Answer Do(const Request& request) {
        if (request.path == QLatin1String("/device/code")) {
            return Json({{"device_code", "a device"}, {"user_code", "ABCD-EFGH"}, {"verification_url", Address().toStdString() + "/device"},
                         {"expires_in", 1800}, {"interval", 1}});
        }
        if (request.path == QLatin1String("/token")) {
            return Token(request);
        }
        if (request.headers.value("authorization") != "Bearer access " + QByteArray::number(access_)) {
            return Error(401, "authError");
        }
        const QString files = QStringLiteral("/drive/v3/files");
        if (request.path == QLatin1String("/drive/v3/about")) {
            return Json({{"user", {{"emailAddress", "someone@example.com"}}}});
        }
        if (request.path == QLatin1String("/upload/drive/v3/files")) {
            return request.query.value(QStringLiteral("uploadType")) == QLatin1String("multipart") ? Multipart(request) : Resumable(request);
        }
        if (request.path == files + QStringLiteral("/generateIds")) {
            std::vector<std::string> ids;
            for (int i = 0; i < request.query.value(QStringLiteral("count")).toInt(); ++i) {
                ids.push_back(NewId());
            }
            return Json({{"ids", ids}});
        }
        if (request.path == files) {
            if (request.method == "POST") {
                return Store(nlohmann::json::parse(request.body.toStdString()), {});
            }
            return Find(request);
        }
        const auto found = files_.find(request.path.section(QLatin1Char('/'), -1).toStdString());
        if (found == files_.end()) {
            return Error(404, "notFound");
        }
        if (request.method == "PATCH") {
            found->second.about.merge_patch(nlohmann::json::parse(request.body.toStdString()));
        } else if (request.query.value(QStringLiteral("alt")) == QLatin1String("media")) {
            return {200, found->second.contents, {}};
        }
        return Json(found->second.about);
    }

    Answer Token(const Request& request) {
        const QUrlQuery form(QString::fromLatin1(request.body));
        const auto value = [&form](const char* name) { return form.queryItemValue(QString::fromLatin1(name), QUrl::FullyDecoded); };
        if (value("grant_type") == QLatin1String("urn:ietf:params:oauth:grant-type:device_code")) {
            if (value("device_code") != QLatin1String("a device") || codeAnswer_ == "access_denied") {
                return {403, "{\"error\":\"access_denied\"}", {}};
            }
            if (codeAnswer_ != "allowed") {
                return {428, "{\"error\":\"authorization_pending\"}", {}};
            }
            signedIn_ = true;
            return Json({{"access_token", "access " + std::to_string(access_)}, {"expires_in", 3599}, {"refresh_token", "1//lasting+token"},
                         {"scope", "https://www.googleapis.com/auth/drive.file"}});
        }
        const bool isFirst = value("grant_type") == QLatin1String("authorization_code");
        const bool fits = isFirst ? value("code") == QLatin1String("4/the code") && !value("code_verifier").isEmpty()
                                  : value("refresh_token") == QLatin1String("1//lasting+token") && signedIn_;
        if (!fits || value("client_secret") != QLatin1String("not a secret")) {
            return {400, "{\"error\":\"invalid_grant\"}", {}};
        }
        nlohmann::json answer{{"access_token", "access " + std::to_string(access_)}, {"expires_in", 3599}, {"scope", "https://www.googleapis.com/auth/drive.file"}};
        if (isFirst) {
            signedIn_ = true;
            answer["refresh_token"] = "1//lasting+token";
        }
        return Json(answer);
    }

    Answer Store(nlohmann::json about, const QByteArray& contents) {
        const std::string id = about.contains("id") ? about["id"].get<std::string>() : NewId();
        if (files_.contains(id)) {
            return Error(409, "fileIdInUse");
        }
        about["id"] = id;
        about["trashed"] = false;
        about["createdTime"] = (QStringLiteral("2026-01-01T") + QTime(0, 0).addSecs(static_cast<int>(files_.size())).toString(QStringLiteral("HH:mm:ss.zzz")) + QLatin1Char('Z')).toStdString();
        about["size"] = std::to_string(contents.size());
        about["sha256Checksum"] = QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex().toStdString();
        files_[id] = {about, contents};
        return Json(about);
    }

    Answer Multipart(const Request& request) {
        const QByteArray type = request.headers.value("content-type");
        const QByteArray edge = "--" + type.mid(type.indexOf("boundary=") + 9);
        const auto part = [&request, &edge](qsizetype from) {
            const auto start = request.body.indexOf("\r\n\r\n", from) + 4;
            return request.body.mid(start, request.body.indexOf("\r\n" + edge, start) - start);
        };
        const auto second = request.body.indexOf(edge, edge.size());
        return Store(nlohmann::json::parse(part(0).toStdString()), part(second));
    }

    Answer Resumable(const Request& request) {
        const QString upload = request.query.value(QStringLiteral("upload_id"));
        if (upload.isEmpty()) {
            const std::string id = NewId();
            uploads_[id] = {nlohmann::json::parse(request.body.toStdString()), {}};
            return {200, {}, "Location: " + Address().toLatin1() + "/upload/drive/v3/files?uploadType=resumable&upload_id=" + QByteArray::fromStdString(id) + "\r\n"};
        }
        auto& sent = uploads_[upload.toStdString()];
        const QByteArray range = request.headers.value("content-range"); // "bytes 0-9/20" or "bytes */20"
        const auto all = range.mid(range.indexOf('/') + 1).toLongLong();
        if (!range.contains('*') && range.mid(6, range.indexOf('-') - 6).toLongLong() == sent.contents.size()) {
            sent.contents += request.body;
        }
        if (sent.contents.size() < all) {
            return {308, {}, sent.contents.isEmpty() ? QByteArray() : "Range: bytes=0-" + QByteArray::number(sent.contents.size() - 1) + "\r\n"};
        }
        if (sent.about.contains("done")) {
            return Json(files_[sent.about["done"].get<std::string>()].about);
        }
        const Answer answer = Store(sent.about, sent.contents);
        sent.about["done"] = nlohmann::json::parse(answer.body.toStdString())["id"];
        return answer;
    }

    Answer Find(const Request& request) const {
        const QString query = request.query.value(QStringLiteral("q"));
        const auto between = [&query](const QString& before) {
            const auto start = query.indexOf(before);
            return start < 0 ? QString() : query.mid(start + before.size()).section(QLatin1Char('\''), 0, 0);
        };
        const std::string label = between(QStringLiteral("key='")).toStdString();
        const std::string value = between(QStringLiteral("value='")).toStdString();
        const bool inFolder = query.contains(QLatin1String("in parents"));
        const std::string parent = between(QStringLiteral("} and '")).toStdString();
        // Pages of ten, so that a program which forgets the other pages is noticed.
        const int skip = request.query.value(QStringLiteral("pageToken")).toInt();
        nlohmann::json found = nlohmann::json::array();
        int number = 0;
        for (const auto& [id, file] : files_) {
            const bool fits = !file.about["trashed"].get<bool>() && HasLabel(file, label, value) &&
                              (!inFolder || file.about.value("parents", std::vector<std::string>{}) == std::vector<std::string>{parent});
            if (fits && ++number > skip && found.size() < 10) {
                found.push_back(file.about);
            }
        }
        nlohmann::json answer{{"files", found}};
        if (number > skip + 10) {
            answer["nextPageToken"] = std::to_string(skip + 10);
        }
        return Json(answer);
    }

    mutable QMutex guard_;
    std::map<std::string, File> files_;
    std::map<std::string, File> uploads_;
    std::function<Trouble(const Request&)> trouble_;
    int access_ = 1;
    bool signedIn_ = true;
    std::string codeAnswer_;
    int ids_ = 0;
    /// No ID comes twice, also not in the next test: programs keep what they know about a vault.
    std::string run_ = QUuid::createUuid().toString(QUuid::Id128).toStdString();
    int requests_ = 0;
    QThread thread_;
    QTcpServer* server_ = nullptr;
    int port_ = 0;
};

} // namespace spark3d::test
