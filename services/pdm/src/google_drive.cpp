#include "spark3d/services/pdm/google_drive.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace spark3d::services::pdm {

using json = nlohmann::json;

namespace {

constexpr int kQuietMs = 30000;
constexpr int kTries = 5;
constexpr std::size_t kAtOnce = 8;
constexpr qint64 kPart = 8 * 1024 * 1024; // Google wants a multiple of 256 KB.
constexpr const char* kScope = "https://www.googleapis.com/auth/drive.file";

QString NameOfFile(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

QString Secret() {
    quint32 numbers[8];
    QRandomGenerator::system()->fillRange(numbers);
    return QString::fromLatin1(
        QByteArray(reinterpret_cast<const char*>(numbers), sizeof(numbers)).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

/// Values as a web form writes them. QUrlQuery leaves a plus as it is, which a server reads as a space.
QByteArray Form(const std::vector<std::pair<QString, QString>>& values) {
    QByteArray text;
    for (const auto& [name, value] : values) {
        if (!text.isEmpty()) {
            text += '&';
        }
        text += QUrl::toPercentEncoding(name) + '=' + QUrl::toPercentEncoding(value);
    }
    return text;
}

QUrl With(QUrl url, const QString& path, const std::vector<std::pair<QString, QString>>& values) {
    url.setPath(url.path() + path);
    url.setQuery(QString::fromLatin1(Form(values)));
    return url;
}

QString Q(const std::string& text) {
    return QString::fromStdString(text);
}

/// An ID becomes a part of an address, so it must not say more than that.
const std::string& Checked(const std::string& id) {
    const auto fits = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; };
    if (id.empty() || id.size() > 200 || !std::ranges::all_of(id, fits)) {
        throw VaultError("The vault in Google Drive names a file that cannot exist.");
    }
    return id;
}

template <typename T>
T Field(const json& object, const char* name) {
    try {
        return object.is_object() ? object.value(name, T{}) : T{};
    } catch (const json::exception&) {
        return T{};
    }
}

GoogleDrive::Item ItemOf(const json& file) {
    GoogleDrive::Item item{Field<std::string>(file, "id"), Field<std::string>(file, "name"), Field<std::string>(file, "createdTime"),
                           Field<std::map<std::string, std::string>>(file, "appProperties"), 0, Field<std::string>(file, "sha256Checksum")};
    item.size = Q(Field<std::string>(file, "size")).toLongLong(); // Google writes it as text.
    return item;
}

/// Waits for the answer, and ends it when `stopped` says so.
void WaitFor(QNetworkReply& reply, const std::function<bool()>& stopped) {
    QEventLoop loop;
    QObject::connect(&reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer look;
    QObject::connect(&look, &QTimer::timeout, &reply, [&]() {
        if (stopped && stopped()) {
            reply.abort();
        }
    });
    look.start(100);
    if (!reply.isFinished()) {
        loop.exec();
    }
}

/// The lasting part of an answer of Google to a sign-in. Throws VaultError.
std::string LastingIn(const json& answer) {
    // The user can take away the tick for the files on Google's page.
    if (answer.contains("scope") && !Q(Field<std::string>(answer, "scope")).split(QLatin1Char(' ')).contains(QLatin1String(kScope))) {
        throw VaultError("Spark Designer was not allowed to keep files in Google Drive. Connect again, and leave the tick for Google Drive on Google's page.");
    }
    const auto token = Field<std::string>(answer, "refresh_token");
    if (token.empty()) {
        throw VaultError("Google gave no lasting sign-in. Connect again.");
    }
    return token;
}

/// Asks for a token. Throws VaultError.
json AskForToken(QNetworkAccessManager& manager, const QUrl& address, const std::vector<std::pair<QString, QString>>& values,
                 const std::function<void(QNetworkReply&)>& wait) {
    QNetworkRequest http(address);
    http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    http.setTransferTimeout(kQuietMs);
    const std::unique_ptr<QNetworkReply> reply(manager.post(http, Form(values)));
    wait(*reply);
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const json answer = json::parse(reply->readAll().toStdString(), nullptr, false);
    if (status == 200 && !Field<std::string>(answer, "access_token").empty()) {
        return answer;
    }
    if (status == 0 || status == 200 || status >= 500 || status == 429) {
        throw VaultError("Google does not answer. Check the connection to the internet.", VaultError::Kind::Connection);
    }
    const auto error = Field<std::string>(answer, "error");
    if (error == "invalid_client" || error == "unauthorized_client") {
        throw VaultError("Google does not know this client file any more. Make a new one in the Google Cloud project, and connect again.",
                         VaultError::Kind::SignIn);
    }
    throw VaultError("The sign-in at Google has ended. Connect again.", VaultError::Kind::SignIn);
}

} // namespace

GoogleClient GoogleClient::Read(const std::filesystem::path& path) {
    QFile file(NameOfFile(path));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 100'000) {
        throw VaultError("The client file of Google cannot be read.");
    }
    const json text = json::parse(file.readAll().toStdString(), nullptr, false);
    const auto installed = text.is_object() ? text.find("installed") : text.end();
    if (text.is_object() && installed == text.end() && text.contains("web")) {
        throw VaultError("This client is for a web site. Make one of the type \"Desktop app\" in the Google Cloud project.");
    }
    GoogleClient client;
    if (installed != text.end()) {
        client = {Field<std::string>(*installed, "client_id"), Field<std::string>(*installed, "client_secret")};
    }
    if (client.id.empty() || client.secret.empty()) {
        throw VaultError("This is not a client file of Google. Its name usually starts with client_secret and ends with .json.");
    }
    return client;
}

GoogleAddresses GoogleAddresses::Current() {
    GoogleAddresses addresses;
    const QUrl other(qEnvironmentVariable("SPARK3D_GOOGLE_STAND_IN")); // For tests, and only on this computer
    if (other.isValid() && other.scheme() == QLatin1String("http") && other.host() == QLatin1String("127.0.0.1")) {
        for (QUrl* url : {&addresses.signIn, &addresses.token, &addresses.code, &addresses.drive, &addresses.upload}) {
            url->setScheme(other.scheme());
            url->setHost(other.host());
            url->setPort(other.port());
        }
    }
    return addresses;
}

std::string SignInToGoogle(const GoogleClient& client, const GoogleAddresses& addresses, const std::function<void(const QUrl&)>& open,
                           const std::function<bool()>& stopped) {
    // The browser brings the answer to this port, which only this computer can reach.
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) {
        throw VaultError("Spark Designer cannot receive the answer of the browser. " + server.errorString().toStdString());
    }
    const QString back = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const QString state = Secret();
    const QString proof = Secret();
    const QString shown = QString::fromLatin1(QCryptographicHash::hash(proof.toLatin1(), QCryptographicHash::Sha256)
                                                  .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    QString code;
    bool refused = false;
    QEventLoop loop;
    QObject::connect(&server, &QTcpServer::newConnection, &loop, [&]() {
        while (QTcpSocket* socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, &loop, [&, socket]() {
                if (!socket->canReadLine()) {
                    if (socket->bytesAvailable() > 16'000) {
                        socket->abort();
                    }
                    return;
                }
                const QList<QByteArray> words = socket->readLine().split(' ');
                socket->readAll();
                const QUrlQuery query(QUrl(QString::fromLatin1(words.value(1))));
                const bool ours = words.value(0) == "GET" && query.queryItemValue(QStringLiteral("state")) == state;
                const QString got = ours ? query.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded) : QString();
                const QByteArray text = !ours           ? QByteArrayLiteral("Nothing here.")
                                        : got.isEmpty() ? QByteArrayLiteral("Spark Designer may not use Google Drive. You can close this page.")
                                                        : QByteArrayLiteral("Spark Designer is connected to Google Drive. Close this page and go back to Spark Designer.");
                const QByteArray page = "<!DOCTYPE html><meta charset=\"utf-8\"><title>Spark Designer</title><p style=\"font: 18px sans-serif; margin: 3em\">" + text;
                socket->write((ours ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") +
                              QByteArrayLiteral("\r\nContent-Type: text/html; charset=utf-8\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: ") +
                              QByteArray::number(page.size()) + "\r\n\r\n" + page);
                QObject::connect(socket, &QTcpSocket::bytesWritten, &loop, [&, socket, ours, got]() {
                    if (socket->bytesToWrite() > 0) {
                        return;
                    }
                    socket->disconnectFromHost();
                    if (ours) {
                        code = got;
                        refused = got.isEmpty();
                        loop.quit();
                    }
                });
            });
        }
    });
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, &loop, [&]() {
        if (stopped && stopped()) {
            loop.quit();
        }
    });
    watch.start(100);
    QTimer::singleShot(10 * 60 * 1000, &loop, &QEventLoop::quit);
    open(With(addresses.signIn, {},
              {{QStringLiteral("client_id"), Q(client.id)},
               {QStringLiteral("redirect_uri"), back},
               {QStringLiteral("response_type"), QStringLiteral("code")},
               {QStringLiteral("scope"), QLatin1String(kScope)},
               {QStringLiteral("code_challenge"), shown},
               {QStringLiteral("code_challenge_method"), QStringLiteral("S256")},
               {QStringLiteral("state"), state},
               {QStringLiteral("access_type"), QStringLiteral("offline")},
               {QStringLiteral("prompt"), QStringLiteral("consent")}}));
    loop.exec();
    if (stopped && stopped()) {
        throw VaultError("Cancelled.");
    }
    if (code.isEmpty()) {
        throw VaultError(refused ? "Google did not let Spark Designer in, or you declined." : "Nobody signed in at Google. Connect again.");
    }
    QNetworkAccessManager manager;
    manager.setAutoDeleteReplies(false);
    manager.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    const json answer = AskForToken(manager, addresses.token,
                                    {{QStringLiteral("client_id"), Q(client.id)},
                                     {QStringLiteral("client_secret"), Q(client.secret)},
                                     {QStringLiteral("code"), code},
                                     {QStringLiteral("code_verifier"), proof},
                                     {QStringLiteral("grant_type"), QStringLiteral("authorization_code")},
                                     {QStringLiteral("redirect_uri"), back}},
                                    [&stopped](QNetworkReply& reply) { WaitFor(reply, stopped); });
    return LastingIn(answer);
}

std::string SignInToGoogleWithCode(const GoogleClient& client, const GoogleAddresses& addresses,
                                   const std::function<void(const QUrl& page, const QString& code)>& show, const std::function<bool()>& stopped) {
    QNetworkAccessManager manager;
    manager.setAutoDeleteReplies(false);
    manager.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    const auto ask = [&](const QUrl& address, const std::vector<std::pair<QString, QString>>& values) {
        QNetworkRequest http(address);
        http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
        http.setTransferTimeout(kQuietMs);
        const std::unique_ptr<QNetworkReply> reply(manager.post(http, Form(values)));
        WaitFor(*reply, stopped);
        if (stopped && stopped()) {
            throw VaultError("Cancelled.");
        }
        return std::pair{reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), json::parse(reply->readAll().toStdString(), nullptr, false)};
    };
    const auto [status, asked] = ask(addresses.code, {{QStringLiteral("client_id"), Q(client.id)}, {QStringLiteral("scope"), QLatin1String(kScope)}});
    const QUrl page(Q(Field<std::string>(asked, "verification_url")));
    const QString code = Q(Field<std::string>(asked, "user_code"));
    const auto device = Field<std::string>(asked, "device_code");
    if (status == 400 || status == 401) {
        throw VaultError("Google gives this client no code. A phone or tablet needs the file of a client of the type \"TVs and Limited Input devices\".",
                         VaultError::Kind::SignIn);
    }
    if (status != 200 || code.isEmpty() || device.empty()) {
        throw VaultError("Google does not answer. Check the connection to the internet.", VaultError::Kind::Connection);
    }
    const bool isGoogle = page.scheme() == QLatin1String("https") && (page.host() == QLatin1String("google.com") || page.host().endsWith(QLatin1String(".google.com")));
    if (!isGoogle && page.host() != addresses.code.host()) {
        throw VaultError("The answer of Google cannot be read.", VaultError::Kind::Connection);
    }
    show(page, code);
    qint64 wait = std::clamp<std::int64_t>(Field<std::int64_t>(asked, "interval"), 1, 60) * 1000;
    QElapsedTimer since;
    since.start();
    const qint64 lasts = std::clamp<std::int64_t>(Field<std::int64_t>(asked, "expires_in"), 60, 3600) * 1000;
    while (since.elapsed() < lasts) {
        QElapsedTimer pause;
        pause.start();
        while (pause.elapsed() < wait) {
            QEventLoop loop;
            QTimer::singleShot(100, &loop, &QEventLoop::quit);
            loop.exec();
            if (stopped && stopped()) {
                throw VaultError("Cancelled.");
            }
        }
        const auto [told, answer] = ask(addresses.token, {{QStringLiteral("client_id"), Q(client.id)},
                                                          {QStringLiteral("client_secret"), Q(client.secret)},
                                                          {QStringLiteral("device_code"), Q(device)},
                                                          {QStringLiteral("grant_type"), QStringLiteral("urn:ietf:params:oauth:grant-type:device_code")}});
        if (told == 200 && answer.is_object()) {
            return LastingIn(answer);
        }
        const auto error = Field<std::string>(answer, "error");
        if (error == "slow_down") {
            wait += 5000;
        } else if (error == "access_denied") {
            throw VaultError("Google did not let Spark Designer in, or you declined.");
        } else if (told >= 400 && told < 500 && told != 429 && error != "authorization_pending") {
            throw VaultError("The code is no longer valid. Connect again.");
        } // Without an answer it asks again: a phone often has no connection while another app is in front.
    }
    throw VaultError("Nobody signed in at Google. Connect again.");
}

struct GoogleDrive::Network {
    QNetworkAccessManager manager;
    QByteArray access;
    QElapsedTimer since;
    qint64 lasts = 0; // Milliseconds
};

GoogleDrive::GoogleDrive(GoogleClient client, std::string token, GoogleAddresses addresses)
    : client_(std::move(client)), token_(std::move(token)), addresses_(std::move(addresses)), network_(std::make_unique<Network>()) {
    network_->manager.setAutoDeleteReplies(false);
    network_->manager.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
}

GoogleDrive::~GoogleDrive() = default;

void GoogleDrive::Wait(QNetworkReply& reply) const {
    QEventLoop loop;
    QObject::connect(&reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, &reply, [this, &reply]() {
        if (cancelled_) {
            reply.abort();
        }
    });
    watch.start(100);
    if (!reply.isFinished()) {
        loop.exec();
    }
}

void GoogleDrive::Pause(int milliseconds) const {
    QElapsedTimer timer;
    timer.start();
    while (!cancelled_ && timer.elapsed() < milliseconds) {
        QEventLoop loop;
        QTimer::singleShot(std::min(100, milliseconds), &loop, &QEventLoop::quit);
        loop.exec();
    }
}

void GoogleDrive::Renew() {
    const json answer = AskForToken(network_->manager, addresses_.token,
                                    {{QStringLiteral("client_id"), Q(client_.id)},
                                     {QStringLiteral("client_secret"), Q(client_.secret)},
                                     {QStringLiteral("refresh_token"), Q(token_)},
                                     {QStringLiteral("grant_type"), QStringLiteral("refresh_token")}},
                                    [this](QNetworkReply& reply) { Wait(reply); });
    network_->access = "Bearer " + QByteArray::fromStdString(Field<std::string>(answer, "access_token"));
    network_->lasts = (std::max<std::int64_t>(Field<std::int64_t>(answer, "expires_in"), 120) - 60) * 1000;
    network_->since.start();
}

QNetworkRequest GoogleDrive::Request(const QUrl& url) {
    QNetworkRequest http(url);
    http.setRawHeader("Authorization", network_->access);
    http.setTransferTimeout(kQuietMs);
    return http;
}

json GoogleDrive::Parse(const Answer& answer) {
    json read = json::parse(answer.body.toStdString(), nullptr, false);
    if (!read.is_object()) {
        throw VaultError("The answer of Google Drive cannot be read.", VaultError::Kind::Connection);
    }
    return read;
}

namespace {

/// Google's short name for what went wrong, and its sentence.
std::pair<std::string, std::string> ReasonIn(const QByteArray& body) {
    const json answer = json::parse(body.toStdString(), nullptr, false);
    const auto error = Field<json>(answer, "error");
    const auto list = Field<json>(error, "errors");
    return {list.is_array() && !list.empty() ? Field<std::string>(list.front(), "reason") : std::string(), Field<std::string>(error, "message")};
}

bool IsShortTrouble(int status, const QByteArray& body) {
    if (status == 0 || status == 408 || status == 429 || status >= 500) {
        return true;
    }
    if (status != 403) {
        return false;
    }
    const auto reason = ReasonIn(body).first;
    return reason == "rateLimitExceeded" || reason == "userRateLimitExceeded";
}

} // namespace

void GoogleDrive::Refuse(const Answer& answer) const {
    if (cancelled_) {
        throw VaultError("Cancelled.");
    }
    if (answer.status == 0) {
        throw VaultError("The connection to Google Drive failed. " + answer.trouble.toStdString(), VaultError::Kind::Connection);
    }
    if (answer.status == 401) {
        throw VaultError("The sign-in at Google has ended. Connect again.", VaultError::Kind::SignIn);
    }
    if (IsShortTrouble(answer.status, answer.body)) {
        throw VaultError("Google Drive is too busy to answer. Try again in a few minutes.", VaultError::Kind::Connection);
    }
    const auto [reason, text] = ReasonIn(answer.body);
    if (reason == "storageQuotaExceeded") {
        throw VaultError("Your Google Drive is full. Make room in it, and try again.");
    }
    if (reason == "accessNotConfigured") {
        throw VaultError("The Google Drive API is not turned on in your Google Cloud project. Turn it on, wait a few minutes, and try again.");
    }
    throw VaultError("Google Drive answered with the error " + std::to_string(answer.status) + ". " + text);
}

GoogleDrive::Answer GoogleDrive::Send(const Start& start, const std::vector<int>& accepted) {
    bool renewed = false;
    for (int i = 1;; ++i) {
        if (network_->access.isEmpty() || network_->since.elapsed() > network_->lasts) {
            Renew();
        }
        const std::unique_ptr<QNetworkReply> reply(start());
        Wait(*reply);
        Answer answer{reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll(), reply->errorString()};
        const bool whole = reply->error() == QNetworkReply::NoError || answer.status >= 300;
        if (!whole) {
            answer.status = 0; // The rest of the answer was lost.
        }
        if (std::ranges::find(accepted, answer.status) != accepted.end()) {
            return answer;
        }
        if (cancelled_) {
            Refuse(answer);
        }
        if (answer.status == 401 && !renewed) {
            renewed = true;
            network_->access.clear();
            continue;
        }
        if (i >= kTries || !IsShortTrouble(answer.status, answer.body)) {
            Refuse(answer);
        }
        Pause((250 << i) + static_cast<int>(QRandomGenerator::global()->bounded(250)));
    }
}

std::string GoogleDrive::Account() {
    const auto answer = Send([this] { return network_->manager.get(Request(With(addresses_.drive, QStringLiteral("/about"), {{QStringLiteral("fields"), QStringLiteral("user(emailAddress)")}}))); }, {200});
    return Field<std::string>(Field<json>(Parse(answer), "user"), "emailAddress");
}

std::vector<std::string> GoogleDrive::NewIds(int count) {
    const auto answer = Send(
        [this, count] {
            return network_->manager.get(Request(With(addresses_.drive, QStringLiteral("/files/generateIds"),
                                                      {{QStringLiteral("count"), QString::number(count)}, {QStringLiteral("space"), QStringLiteral("drive")}})));
        },
        {200});
    auto ids = Field<std::vector<std::string>>(Parse(answer), "ids");
    if (ids.empty()) {
        throw VaultError("The answer of Google Drive cannot be read.", VaultError::Kind::Connection);
    }
    for (const auto& id : ids) {
        static_cast<void>(Checked(id));
    }
    return ids;
}

std::vector<GoogleDrive::Item> GoogleDrive::Find(const std::string& label, const std::string& value, const std::string& parent) {
    QString query = QStringLiteral("trashed = false and appProperties has { key='%1' and value='%2' }").arg(Q(label), Q(value));
    if (!parent.empty()) {
        query += QStringLiteral(" and '%1' in parents").arg(Q(Checked(parent)));
    }
    std::vector<Item> found;
    QString page;
    do {
        std::vector<std::pair<QString, QString>> values{
            {QStringLiteral("q"), query},
            {QStringLiteral("pageSize"), QStringLiteral("1000")},
            {QStringLiteral("fields"), QStringLiteral("nextPageToken,files(id,name,createdTime,appProperties,size,sha256Checksum)")}};
        if (!page.isEmpty()) {
            values.emplace_back(QStringLiteral("pageToken"), page);
        }
        const json answer = Parse(Send([&] { return network_->manager.get(Request(With(addresses_.drive, QStringLiteral("/files"), values))); }, {200}));
        for (const auto& file : Field<json>(answer, "files")) {
            found.push_back(ItemOf(file));
            static_cast<void>(Checked(found.back().id));
        }
        page = Q(Field<std::string>(answer, "nextPageToken"));
    } while (!page.isEmpty());
    return found;
}

std::string GoogleDrive::MakeFolder(const std::string& name, const std::map<std::string, std::string>& labels) {
    const json about{{"name", name}, {"mimeType", "application/vnd.google-apps.folder"}, {"appProperties", labels}};
    const auto answer = Send(
        [&] {
            QNetworkRequest http = Request(With(addresses_.drive, QStringLiteral("/files"), {{QStringLiteral("fields"), QStringLiteral("id")}}));
            http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=UTF-8"));
            return network_->manager.post(http, QByteArray::fromStdString(about.dump()));
        },
        {200});
    return Checked(Field<std::string>(Parse(answer), "id"));
}

void GoogleDrive::Bin(const std::string& id) {
    Send(
        [&] {
            QNetworkRequest http = Request(With(addresses_.drive, QStringLiteral("/files/") + Q(Checked(id)), {{QStringLiteral("fields"), QStringLiteral("id")}}));
            http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=UTF-8"));
            return network_->manager.sendCustomRequest(http, "PATCH", QByteArrayLiteral("{\"trashed\":true}"));
        },
        {200});
}

std::optional<bool> GoogleDrive::IsBinned(const std::string& id) {
    const auto answer = Send([&] { return network_->manager.get(Request(With(addresses_.drive, QStringLiteral("/files/") + Q(Checked(id)), {{QStringLiteral("fields"), QStringLiteral("trashed")}}))); },
                             {200, 404});
    return answer.status == 404 ? std::nullopt : std::optional(Field<bool>(Parse(answer), "trashed"));
}

bool GoogleDrive::Make(const std::string& id, const std::string& parent, const std::string& name, const std::map<std::string, std::string>& labels,
                       const std::string& text) {
    const json about{{"id", Checked(id)}, {"name", name}, {"parents", {Checked(parent)}}, {"mimeType", "application/json"}, {"appProperties", labels}};
    const QByteArray edge = "spark3d" + Secret().toLatin1();
    const QByteArray body = "--" + edge + "\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n" + QByteArray::fromStdString(about.dump()) + "\r\n--" + edge +
                            "\r\nContent-Type: application/json\r\n\r\n" + QByteArray::fromStdString(text) + "\r\n--" + edge + "--\r\n";
    const auto answer = Send(
        [&] {
            QNetworkRequest http = Request(With(addresses_.upload, QStringLiteral("/files"),
                                                {{QStringLiteral("uploadType"), QStringLiteral("multipart")}, {QStringLiteral("fields"), QStringLiteral("id")}}));
            http.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("multipart/related; boundary=" + edge));
            return network_->manager.post(http, body);
        },
        {200, 409});
    return answer.status == 200;
}

std::vector<std::optional<std::string>> GoogleDrive::Read(const std::vector<std::string>& ids) {
    const auto ask = [this](const std::string& id) {
        return network_->manager.get(Request(With(addresses_.drive, QStringLiteral("/files/") + Q(Checked(id)), {{QStringLiteral("alt"), QStringLiteral("media")}})));
    };
    std::vector<std::optional<std::string>> texts(ids.size());
    for (std::size_t first = 0; first < ids.size(); first += kAtOnce) {
        const std::size_t end = std::min(ids.size(), first + kAtOnce);
        // All but the first of these start ahead. Whatever goes wrong with them is asked for again.
        std::map<std::size_t, std::unique_ptr<QNetworkReply>> ahead;
        if (!network_->access.isEmpty()) {
            for (std::size_t i = first + 1; i < end; ++i) {
                ahead[i].reset(ask(ids[i]));
            }
        }
        for (std::size_t i = first; i < end; ++i) {
            if (const auto found = ahead.find(i); found != ahead.end()) {
                Wait(*found->second);
                if (found->second->error() == QNetworkReply::NoError &&
                    found->second->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
                    texts[i] = found->second->readAll().toStdString();
                    continue;
                }
            }
            if (const auto answer = Send([&] { return ask(ids[i]); }, {200, 404}); answer.status == 200) {
                texts[i] = answer.body.toStdString();
            }
        }
    }
    return texts;
}

GoogleDrive::Item GoogleDrive::Upload(const std::filesystem::path& path, const std::string& parent, const std::string& hash, const Progress& progress) {
    QFile file(NameOfFile(path));
    if (!file.open(QIODevice::ReadOnly)) {
        throw VaultError(file.fileName().toStdString() + " cannot be read. " + file.errorString().toStdString());
    }
    const qint64 all = file.size();
    const json about{{"name", hash}, {"parents", {Checked(parent)}}, {"mimeType", "application/octet-stream"}, {"appProperties", {{"spark3d", "content"}}}};
    QUrl place;
    Send(
        [&] {
            QNetworkRequest http =
                Request(With(addresses_.upload, QStringLiteral("/files"),
                             {{QStringLiteral("uploadType"), QStringLiteral("resumable")}, {QStringLiteral("fields"), QStringLiteral("id,name,size,sha256Checksum")}}));
            http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=UTF-8"));
            http.setRawHeader("X-Upload-Content-Type", "application/octet-stream");
            http.setRawHeader("X-Upload-Content-Length", QByteArray::number(all));
            auto* reply = network_->manager.post(http, QByteArray::fromStdString(about.dump()));
            QObject::connect(reply, &QNetworkReply::finished, reply, [reply, &place]() { place = QUrl::fromEncoded(reply->rawHeader("Location")); });
            return reply;
        },
        {200});
    // The access goes along, so it must stay with Google.
    if (place.scheme() != addresses_.upload.scheme() || place.port() != addresses_.upload.port() ||
        (place.host() != addresses_.upload.host() && !place.host().endsWith(QLatin1String(".googleapis.com")))) {
        throw VaultError("The answer of Google Drive cannot be read.", VaultError::Kind::Connection);
    }
    qint64 sent = 0;
    bool ask = false; // How much arrived before the connection was lost
    int troubles = 0;
    for (;;) {
        QByteArray part;
        if (!ask) {
            if (!file.seek(sent)) {
                throw VaultError(file.fileName().toStdString() + " cannot be read. " + file.errorString().toStdString());
            }
            part = file.read(kPart);
            if (part.size() != std::min(kPart, all - sent)) {
                throw VaultError(file.fileName().toStdString() + " changed while it was sent. Try again.");
            }
        }
        if (network_->since.elapsed() > network_->lasts) {
            Renew();
        }
        QNetworkRequest http = Request(place);
        http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
        const QByteArray total = QByteArray::number(all);
        if (all > 0 || ask) {
            http.setRawHeader("Content-Range", part.isEmpty() ? "bytes */" + total
                                                          : "bytes " + QByteArray::number(sent) + "-" + QByteArray::number(sent + part.size() - 1) + "/" + total);
        }
        const std::unique_ptr<QNetworkReply> reply(network_->manager.put(http, part));
        if (progress && !ask) {
            QObject::connect(reply.get(), &QNetworkReply::uploadProgress, reply.get(), [&progress, sent, all](qint64 done, qint64) { progress(sent + done, all); });
        }
        Wait(*reply);
        const Answer answer{reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll(), reply->errorString()};
        if (cancelled_) {
            Refuse(answer);
        }
        if ((answer.status == 200 || answer.status == 201) && reply->error() == QNetworkReply::NoError) {
            const json made = Parse(answer);
            Item item = ItemOf(made);
            if (item.size != all || Field<std::string>(made, "sha256Checksum") != hash) {
                Bin(Checked(item.id));
                throw VaultError("The file was damaged on the way. Try again.");
            }
            static_cast<void>(Checked(item.id));
            return item;
        }
        if (answer.status == 308) {
            const QByteArray range = reply->rawHeader("Range"); // Such as "bytes=0-8388607", or none
            const qint64 arrived = range.isEmpty() ? 0 : range.mid(range.lastIndexOf('-') + 1).toLongLong() + 1;
            if (arrived < 0 || arrived > all) {
                throw VaultError("The answer of Google Drive cannot be read.", VaultError::Kind::Connection);
            }
            troubles = arrived > sent ? 0 : troubles;
            sent = arrived;
            ask = false;
            if (all > 0 && sent < all && ++troubles <= kTries) {
                continue;
            }
        }
        if (++troubles >= kTries || !(IsShortTrouble(answer.status, answer.body) || answer.status == 200 || answer.status == 308)) {
            Refuse(answer.status == 200 || answer.status == 308 ? Answer{0, {}, answer.trouble} : answer);
        }
        Pause((250 << troubles) + static_cast<int>(QRandomGenerator::global()->bounded(250)));
        ask = true;
    }
}

void GoogleDrive::Download(const std::string& id, const std::string& hash, const std::filesystem::path& path, const Progress& progress) {
    QFile file(NameOfFile(path));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        throw VaultError(file.fileName().toStdString() + " cannot be written. " + file.errorString().toStdString());
    }
    QCryptographicHash sum(QCryptographicHash::Sha256);
    bool written = true;
    try {
        const auto answer = Send(
            [&] {
                // A second try starts again.
                sum.reset();
                written = file.resize(0) && file.seek(0);
                auto* reply = network_->manager.get(Request(With(addresses_.drive, QStringLiteral("/files/") + Q(Checked(id)), {{QStringLiteral("alt"), QStringLiteral("media")}})));
                const auto take = [&, reply]() {
                    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
                        return; // The reason stays in the reply.
                    }
                    const QByteArray part = reply->readAll();
                    sum.addData(part);
                    written = written && file.write(part) == part.size();
                    if (!written) {
                        reply->abort();
                    }
                };
                QObject::connect(reply, &QNetworkReply::readyRead, reply, take);
                if (progress) {
                    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [&progress](qint64 done, qint64 all) { progress(done, all); });
                }
                return reply;
            },
            {200, 404});
        if (!written || !file.flush()) {
            throw VaultError(file.fileName().toStdString() + " cannot be written. " + file.errorString().toStdString());
        }
        if (answer.status == 404) {
            throw VaultError("The contents of a file are missing in Google Drive. Look for them in the bin of Google Drive, by this name: " + hash);
        }
        sum.addData(answer.body);
        if (!answer.body.isEmpty() && file.write(answer.body) != answer.body.size()) {
            throw VaultError(file.fileName().toStdString() + " cannot be written. " + file.errorString().toStdString());
        }
        if (sum.result().toHex().toStdString() != hash) {
            throw VaultError("The file was damaged on the way. Try again.");
        }
        file.close();
    } catch (const VaultError&) {
        const std::string reason = file.errorString().toStdString();
        file.close();
        file.remove();
        if (!written) {
            throw VaultError(file.fileName().toStdString() + " cannot be written. " + reason);
        }
        throw;
    }
}

} // namespace spark3d::services::pdm
