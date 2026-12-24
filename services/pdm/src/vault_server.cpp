#include "spark3d/services/pdm/vault_server.hpp"

#include "wire.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QPointer>
#include <QRandomGenerator>
#include <QSet>
#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <map>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void LoadWebPage() {
    Q_INIT_RESOURCE(web);
}

namespace spark3d::services::pdm {

using json = nlohmann::json;

namespace {

constexpr qsizetype kMostHeader = 16 * 1024;
constexpr qint64 kMostRequest = 16 * 1024 * 1024;       // Of JSON
constexpr qint64 kMostContent = 8LL * 1024 * 1024 * 1024; // Of one file
constexpr qint64 kPiece = 256 * 1024;
constexpr int kMostConnections = 200;
constexpr int kQuietMs = 60 * 1000;
constexpr qint64 kSessionSeconds = 12 * 3600; // Without a request
constexpr qint64 kMostComment = 96 * 1024; // Of someone without a password
constexpr int kCommentsPerMinute = 10;     // Of one address
constexpr int kFreeTries = 5;
constexpr int kFreeTriesOfName = 20; // From all addresses. More, so that nobody is locked out by someone else's typing errors
constexpr qint64 kWaitSeconds = 60;

qint64 Now() {
    return QDateTime::currentSecsSinceEpoch();
}

QString FileName(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

} // namespace

/// Who is signed in, and who tried too often. Kept in memory: a restart asks everyone to sign in again.
struct VaultServer::Sessions {
    struct Session {
        std::string user;
        qint64 lastUse = 0;
    };
    struct Tries {
        int failed = 0;
        qint64 last = 0;
    };
    QHash<QByteArray, Session> open; // By the hash of the token
    QHash<QString, Tries> tries;     // By address, by name, and by user for a new password
    QHash<QString, Tries> comments;  // By address, for people without a password

    /// Counts a comment on a shared view. False when there were too many in a short time.
    bool MayComment(const QString& who) {
        comments.removeIf([](const auto& entry) { return Now() - entry.value().last > kWaitSeconds; });
        auto& mine = comments[who];
        if (mine.failed == 0) {
            mine.last = Now(); // The minute starts with the first one.
        }
        return ++mine.failed <= kCommentsPerMinute;
    }

    bool MayTry(const QString& who, int most = kFreeTries) {
        tries.removeIf([](const auto& entry) { return Now() - entry.value().last > kWaitSeconds; });
        return tries.value(who).failed < most;
    }

    void Failed(const QString& who) {
        auto& mine = tries[who];
        ++mine.failed;
        mine.last = Now();
    }

    static QByteArray HashOf(const QByteArray& token) { return QCryptographicHash::hash(token, QCryptographicHash::Sha256); }

    QByteArray Start(const std::string& user) {
        std::array<quint32, 8> random{};
        QRandomGenerator::system()->fillRange(random.data(), static_cast<qsizetype>(random.size()));
        const QByteArray token = QByteArray(reinterpret_cast<const char*>(random.data()), static_cast<qsizetype>(sizeof(random))).toHex();
        open.removeIf([](const auto& entry) { return Now() - entry.value().lastUse > kSessionSeconds; });
        open.insert(HashOf(token), {user, Now()});
        return token;
    }

    void End(const std::string& user, const QByteArray& except) {
        const QByteArray keep = HashOf(except);
        open.removeIf([&](const auto& entry) { return entry.value().user == user && entry.key() != keep; });
    }
};

/// One connection, which may bring several requests after each other.
class VaultServer::Connection final : public QObject {
public:
    Connection(VaultServer& server, QTcpSocket* socket) : QObject(&server), server_(server), socket_(socket) {
        ++server_.connections_;
        socket_->setParent(this);
        socket_->setReadBufferSize(4 * kPiece); // A fast sender waits for the disk.
        quiet_.setSingleShot(true);
        connect(&quiet_, &QTimer::timeout, this, [this]() { socket_->abort(); });
        connect(socket_, &QTcpSocket::readyRead, this, [this]() { Read(); });
        connect(socket_, &QTcpSocket::bytesWritten, this, [this]() {
            quiet_.start(kQuietMs);
            Send();
        });
        connect(socket_, &QTcpSocket::disconnected, this, &QObject::deleteLater);
        quiet_.start(kQuietMs);
        QTimer::singleShot(0, this, [this]() {
            if (socket_->state() == QAbstractSocket::UnconnectedState) {
                deleteLater();
            } else {
                Read();
            }
        });
    }
    ~Connection() override {
        --server_.connections_;
        if (upload_.isOpen()) {
            upload_.close();
            upload_.remove();
        }
    }

private:
    struct Refusal {
        int status = 400;
        QString text;
    };

    void Read() {
        quiet_.start(kQuietMs);
        try {
            while (!answering_ && socket_->bytesAvailable() > 0) {
                if (!inBody_) {
                    ReadHeader();
                    if (!inBody_) {
                        return;
                    }
                }
                ReadBody();
            }
        } catch (const Refusal& refusal) {
            closeAfter_ = true; // The rest of the request is not read.
            Answer(refusal.status, json{{"error", refusal.text.toStdString()}});
        } catch (const std::exception& problem) { // Such as a full disk. The others go on working.
            closeAfter_ = true;
            qWarning("A request failed: %s", problem.what()); // It can name folders of the server.
            Answer(500, json{{"error", "The server has a problem. Its own messages say more."}});
        }
    }

    void ReadHeader() {
        header_ += socket_->read(kMostHeader + 4 - header_.size());
        const qsizetype end = header_.indexOf("\r\n\r\n");
        if (end < 0) {
            if (header_.size() > kMostHeader) {
                throw Refusal{431, QStringLiteral("The request is too long.")};
            }
            return;
        }
        body_ = header_.mid(end + 4); // The part of it that came with the header
        const QList<QByteArray> lines = header_.left(end).split('\n');
        header_.clear();
        const QList<QByteArray> first = lines.front().trimmed().split(' ');
        if (first.size() != 3 || !first[2].startsWith("HTTP/1.")) {
            throw Refusal{400, QStringLiteral("This is not a request.")};
        }
        method_ = first[0];
        target_ = first[1];
        static const QSet<QByteArray> kOnlyOnce{"host", "content-length", "transfer-encoding", "authorization", "origin", "sec-fetch-site", "sec-fetch-mode"};
        QHash<QByteArray, QByteArray> fields;
        for (const auto& line : lines.mid(1)) {
            const qsizetype colon = line.indexOf(':');
            if (colon > 0) {
                const QByteArray name = line.left(colon).trimmed().toLower();
                // A program in between could go by the other one.
                if (fields.contains(name) && kOnlyOnce.contains(name)) {
                    throw Refusal{400, QStringLiteral("The request says something twice.")};
                }
                fields.insert(name, line.mid(colon + 1).trimmed());
            }
        }
        // Only the pages of shared views are for web browsers.
        isWeb_ = target_.startsWith("/view/") || target_.startsWith("/view-files/");
        if (isWeb_) {
            CheckBrowser(fields);
        } else if (fields.contains("origin") || fields.contains("sec-fetch-site")) {
            // A web page that the user visits can send requests here, but it cannot leave these out.
            throw Refusal{403, QStringLiteral("This is not a web site.")};
        }
        if (fields.contains("transfer-encoding")) {
            throw Refusal{501, QStringLiteral("Send the length of the contents.")};
        }
        bool isNumber = true;
        const QByteArray length = fields.value("content-length");
        left_ = length.isEmpty() ? 0 : length.toLongLong(&isNumber);
        if (!isNumber || left_ < 0) {
            throw Refusal{400, QStringLiteral("The length is wrong.")};
        }
        closeAfter_ = fields.value("connection").toLower() == "close";
        token_ = fields.value("authorization").startsWith("Bearer ") ? fields.value("authorization").mid(7) : QByteArray();
        inBody_ = true;
        isUpload_ = method_ == "PUT" && target_.startsWith("/content/");
        if (isUpload_) {
            StartUpload();
        } else if (left_ > (isWeb_ ? kMostComment : kMostRequest)) {
            throw Refusal{413, QStringLiteral("The request is too large.")};
        }
        const QByteArray early = body_.left(left_);
        if (early.size() < body_.size()) {
            throw Refusal{400, QStringLiteral("Wait for an answer before the next request.")};
        }
        body_.clear();
        Take(early);
    }

    /// Another web site may lead here with a link, but it may not read or send anything.
    static void CheckBrowser(const QHash<QByteArray, QByteArray>& fields) {
        const QByteArray site = fields.value("sec-fetch-site", "none");
        const bool isPage = fields.value("sec-fetch-mode") == "navigate";
        const QByteArray origin = fields.value("origin");
        if ((site != "none" && site != "same-origin" && !isPage) || (!origin.isEmpty() && origin != "https://" + fields.value("host"))) {
            throw Refusal{403, QStringLiteral("Open the view with its own link.")};
        }
    }

    /// The part of the server that needs no password: only views that someone has shared, by their secret links.
    void HandleWeb() {
        if (method_ == "GET" && target_.startsWith("/view-files/")) {
            const QByteArray name = target_.mid(12);
            if (name != "viewer.js" && name != "viewer.css") {
                throw Refusal{404, QStringLiteral("There is no such page.")};
            }
            SendPage(name, name.endsWith("js") ? "text/javascript; charset=utf-8" : "text/css; charset=utf-8");
            return;
        }
        const QList<QByteArray> parts = target_.split('/'); // "", "view", the secret, and what of it
        const std::string token = parts.value(2).toStdString();
        const auto view = token.size() == 64 ? server_.vault_.FindSharedView(token) : std::nullopt;
        const QByteArray what = parts.size() == 3 ? QByteArray("page") : parts.size() == 4 ? parts[3] : QByteArray();
        if (!view) {
            if (method_ == "GET" && what == "page") {
                SendPage("gone.html", "text/html; charset=utf-8", 404);
                return;
            }
            throw Refusal{404, QStringLiteral("This view is no longer shared.")};
        }
        if (method_ == "GET" && what == "page") {
            SendPage("viewer.html", "text/html; charset=utf-8");
        } else if (method_ == "GET" && what == "model") {
            SendFile(FileName(server_.vault_.SharedViewPath(token)));
        } else if (method_ == "GET" && what == "comments") {
            Answer(200, Comments(*view));
        } else if (method_ == "POST" && what == "comments") {
            if (!server_.sessions_->MayComment(socket_->peerAddress().toString())) {
                throw Refusal{429, QStringLiteral("That was a lot of comments. Wait a minute and try again.")};
            }
            const json request = json::parse(body_.constBegin(), body_.constEnd());
            ViewComment comment;
            comment.name = request.value("name", "");
            comment.text = request.value("text", "");
            comment.mark = request.value("mark", "");
            server_.vault_.AddViewComment(token, comment);
            Answer(200, Comments(server_.vault_.FindSharedView(token).value_or(*view)));
        } else {
            throw Refusal{404, QStringLiteral("There is no such page.")};
        }
    }

    static json Comments(const SharedView& view) {
        return {{"name", view.name}, {"author", view.author}, {"time", view.time}, {"comments", view.comments}};
    }

    void SendPage(const QByteArray& name, const QByteArray& type, int status = 200) {
        LoadWebPage();
        QFile file(QStringLiteral(":/spark3d/pdm/web/") + QString::fromLatin1(name));
        if (!file.open(QIODevice::ReadOnly)) {
            throw VaultError("The page is missing in this version of the server.");
        }
        const QByteArray text = file.readAll();
        StartAnswer(status, type, text.size());
        socket_->write(text);
        Send();
    }

    void StartUpload() {
        const auto user = SignedIn();
        if (user.role < Role::Editor) {
            throw Refusal{403, QStringLiteral("This needs the role Editor.")};
        }
        if (left_ > kMostContent) {
            throw Refusal{413, QStringLiteral("The file is too large.")};
        }
        const auto path = server_.vault_.IncomingFolder() / QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
        upload_.setFileName(FileName(path));
        if (!upload_.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            throw Refusal{507, QStringLiteral("The server could not store the file: %1").arg(upload_.errorString())};
        }
        hash_.reset();
    }

    void Take(const QByteArray& part) {
        left_ -= part.size();
        if (!isUpload_) {
            body_ += part;
            return;
        }
        hash_.addData(part);
        if (upload_.write(part) != part.size()) {
            const QString reason = upload_.errorString();
            upload_.close();
            upload_.remove();
            throw Refusal{507, QStringLiteral("The server could not store the file: %1").arg(reason)};
        }
    }

    void ReadBody() {
        while (left_ > 0 && socket_->bytesAvailable() > 0) {
            Take(socket_->read(std::min(left_, kPiece)));
        }
        if (left_ == 0) {
            inBody_ = false;
            Handle();
        }
    }

    Vault::User SignedIn() {
        auto session = server_.sessions_->open.find(Sessions::HashOf(token_));
        if (token_.isEmpty() || session == server_.sessions_->open.end() || Now() - session->lastUse > kSessionSeconds) {
            throw Refusal{401, QStringLiteral("Sign in to the vault again.")};
        }
        session->lastUse = Now();
        const auto user = server_.vault_.FindUser(session->user);
        if (!user) {
            throw Refusal{401, QStringLiteral("This user can no longer sign in.")};
        }
        return *user;
    }

    void Handle() {
        server_.lastUse_ = Now();
        try {
            if (isUpload_) {
                FinishUpload();
            } else if (isWeb_) {
                HandleWeb();
            } else if (method_ == "GET" && target_.startsWith("/content/")) {
                static_cast<void>(SignedIn());
                SendFile(FileName(server_.vault_.ContentPath(target_.mid(9).toStdString())));
            } else if (method_ == "POST" && target_.startsWith("/api/")) {
                const json request = body_.isEmpty() ? json::object() : json::parse(body_.constBegin(), body_.constEnd());
                Answer(200, Run(target_.mid(5).toStdString(), request));
            } else {
                throw Refusal{404, QStringLiteral("This is the PDM server of SPARK3D. Connect to it from the PDM tab.")};
            }
        } catch (const VaultError& error) {
            Answer(409, json{{"error", error.what()}});
        } catch (const json::exception&) {
            throw Refusal{400, QStringLiteral("The request cannot be read.")};
        } catch (const Refusal& refusal) {
            Answer(refusal.status, json{{"error", refusal.text.toStdString()}}); // The request was read whole, so the next one can come.
        }
    }

    void FinishUpload() {
        const bool written = upload_.flush();
        upload_.close();
        const std::string wanted = target_.mid(9).toStdString();
        try {
            if (!written || hash_.result().toHex().toStdString() != wanted) {
                throw VaultError("The file was damaged on the way. Try again.");
            }
            server_.vault_.AcceptContent(std::filesystem::path(upload_.fileName().toStdU16String()), wanted);
        } catch (const VaultError&) {
            upload_.remove();
            throw;
        }
        Answer(200, json::object());
    }

    void CheckTries(const QString& who, int most = kFreeTries) {
        if (!server_.sessions_->MayTry(who, most)) {
            throw Refusal{429, QStringLiteral("There were too many wrong passwords. Wait a minute and try again.")};
        }
    }

    json SignIn(const json& request) {
        auto& sessions = *server_.sessions_;
        const QString address = socket_->peerAddress().toString();
        const std::string wanted = request.value("user", "");
        // Someone with many addresses guesses for one name. A hash, because anyone can send a long name.
        const QString name = QStringLiteral("name ") +
                             QString::fromLatin1(Sessions::HashOf(QString::fromStdString(wanted).normalized(QString::NormalizationForm_C).toCaseFolded().toUtf8()).toHex());
        CheckTries(address);
        CheckTries(name, kFreeTriesOfName);
        const auto user = server_.vault_.SignIn(wanted, request.value("password", ""));
        if (!user) {
            sessions.Failed(address);
            sessions.Failed(name);
            throw Refusal{401, QStringLiteral("The user name or the password is wrong.")};
        }
        sessions.tries.remove(address);
        return {{"token", sessions.Start(user->name).toStdString()}, {"user", user->name}, {"role", user->role}};
    }

    json Run(const std::string& command, const json& request) {
        Vault& vault = server_.vault_;
        if (command == "about") {
            return {{"program", "SPARK3D PDM"}, {"protocol", kProtocol}, {"version", SPARK3D_VERSION}, {"name", vault.Name()}, {"id", vault.UniqueId()}};
        }
        if (command == "sign-in") {
            return SignIn(request);
        }
        const Vault::User user = SignedIn();
        const auto number = [&request](const char* name) { return request.value(name, Id{0}); };
        const auto text = [&request](const char* name) { return request.value(name, std::string()); };
        const auto files = [&request]() { return request.value("files", std::vector<Id>{}); };
        const auto done = [](auto&&... run) {
            (run(), ...);
            return json::object();
        };
        const std::map<std::string, std::function<json()>> commands{
            {"sign-out", [&] { return done([&] { server_.sessions_->open.remove(Sessions::HashOf(token_)); }); }},
            {"stop",
             [&] {
                 if (user.role != Role::Administrator) {
                     throw VaultError("Only an administrator can stop the server.");
                 }
                 QTimer::singleShot(200, &server_, &VaultServer::StopRequested); // After the answer
                 return json::object();
             }},
            {"folders", [&] { return json(vault.Folders()); }},
            {"files-in", [&] { return json(vault.FilesIn(number("folder"))); }},
            {"files", [&] { return json(vault.Files(files())); }},
            {"files-at", [&] { return json(vault.FilesAt(request.value("paths", std::vector<std::string>{}))); }},
            {"search", [&] { return json(vault.Search(text("text"))); }},
            {"checked-out", [&] { return json(vault.CheckedOutFiles()); }},
            {"deleted", [&] { return json(vault.DeletedFiles()); }},
            {"details", [&] { return json(vault.Details(number("file"))); }},
            {"last-change", [&] { return json{{"id", vault.LastChange()}}; }},
            {"fetch-list", [&] { return json(vault.FetchList(files(), request.value("version", 0))); }},
            {"missing",
             [&] {
                 json missing = json::array();
                 for (const auto& hash : request.value("contents", std::vector<std::string>{})) {
                     if (!vault.HasContent(hash)) {
                         missing.push_back(hash);
                     }
                 }
                 return missing;
             }},
            {"add-folder", [&] { return json{{"id", vault.AddFolder(user, number("folder"), text("name"))}}; }},
            {"rename-folder", [&] { return done([&] { vault.RenameFolder(user, number("folder"), text("name")); }); }},
            {"delete-folder", [&] { return done([&] { vault.DeleteFolder(user, number("folder")); }); }},
            {"rename-file", [&] { return done([&] { vault.RenameFile(user, number("file"), text("name")); }); }},
            {"move-file", [&] { return done([&] { vault.MoveFile(user, number("file"), number("folder")); }); }},
            {"delete-files", [&] { return done([&] { vault.DeleteFiles(user, files()); }); }},
            {"restore-file", [&] { return done([&] { vault.RestoreFile(user, number("file")); }); }},
            {"check-out", [&] { return done([&] { vault.CheckOut(user, files(), text("computer")); }); }},
            {"undo-check-out", [&] { return done([&] { vault.UndoCheckOut(user, files()); }); }},
            {"commit", [&] { return json(vault.CommitFiles(user, request.get<Commit>())); }},
            {"roll-back", [&] { return done([&] { vault.RollBack(user, number("file"), request.value("version", 0), text("comment")); }); }},
            {"set-state",
             [&] {
                 const int state = request.value("state", -1);
                 if (state < 0 || state > static_cast<int>(State::Obsolete)) {
                     throw VaultError("There is no such state.");
                 }
                 return done([&] { vault.SetState(user, files(), static_cast<State>(state), text("comment")); });
             }},
            {"revise", [&] { return done([&] { vault.Revise(user, files(), text("comment")); }); }},
            {"share-view", [&] { return json(vault.ShareView(user, text("name"), text("content"), request.value("days", 0))); }},
            {"shared-views", [&] { return json(vault.SharedViews(user)); }},
            {"delete-shared-view", [&] { return done([&] { vault.DeleteSharedView(user, number("view")); }); }},
            {"delete-view-comment", [&] { return done([&] { vault.DeleteViewComment(user, number("comment")); }); }},
            {"shapes", [&] { return json(vault.Shapes(request.value("endings", std::vector<std::string>{}))); }},
            {"store-shapes", [&] { return done([&] { vault.StoreShapes(user, request.value("shapes", std::map<std::string, std::string>{})); }); }},
            {"users", [&] { return json(vault.Users()); }},
            {"add-user", [&] { return done([&] { vault.AddUser(user, CheckedUser(request), text("password")); }); }},
            {"change-user", [&] { return done([&] { vault.ChangeUser(user, CheckedUser(request)); }); }},
            {"set-password",
             [&] {
                 // Someone at a computer that was left signed in must not take over the user.
                 // Capital letters make no difference in a name, so compare what the vault has.
                 const auto wanted = vault.FindUser(text("name"));
                 const std::string name = wanted ? wanted->name : text("name");
                 if (name == user.name) {
                     const QString who = QStringLiteral("user ") + QString::fromStdString(name); // Never an address
                     CheckTries(who);
                     if (!vault.SignIn(name, text("old"))) {
                         server_.sessions_->Failed(who);
                         throw VaultError("The old password is wrong.");
                     }
                     server_.sessions_->tries.remove(who);
                 }
                 vault.SetPassword(user, name, text("password"));
                 server_.sessions_->End(name, token_);
                 return json::object();
             }},
        };
        const auto found = commands.find(command);
        if (found == commands.end()) {
            throw VaultError("The server does not know this command. Update SPARK3D on the server.");
        }
        return found->second();
    }

    static UserInfo CheckedUser(const json& request) {
        const auto user = request.get<UserInfo>();
        if (user.role < Role::Viewer || user.role > Role::Administrator) {
            throw VaultError("There is no such role.");
        }
        return user;
    }

    void StartAnswer(int status, const QByteArray& type, qint64 size) {
        answering_ = true;
        socket_->write("HTTP/1.1 " + QByteArray::number(status) + " \r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(size) +
                       "\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store"
                       "\r\nReferrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\nCross-Origin-Resource-Policy: same-origin"
                       "\r\nContent-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; "
                       "base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\nConnection: " + (closeAfter_ ? "close" : "keep-alive") +
                       "\r\n\r\n");
    }

    void Answer(int status, const json& content) {
        const QByteArray text = QByteArray::fromStdString(content.dump(-1, ' ', false, json::error_handler_t::replace));
        StartAnswer(status, "application/json", text.size());
        socket_->write(text);
        Send();
    }

    void SendFile(const QString& name) {
        sending_.setFileName(name);
        if (!sending_.open(QIODevice::ReadOnly)) {
            throw VaultError("The contents of this version are missing on the server. Restore them from a backup.");
        }
        StartAnswer(200, "application/octet-stream", sending_.size());
        Send();
    }

    /// Writes the next piece once most of the last one is gone, so that large files do not fill the memory.
    void Send() {
        if (!answering_) {
            return;
        }
        while (sending_.isOpen() && socket_->bytesToWrite() < 2 * kPiece) {
            const QByteArray piece = sending_.read(kPiece);
            if (piece.isEmpty()) {
                const bool whole = sending_.atEnd() && sending_.error() == QFileDevice::NoError;
                sending_.close();
                if (!whole) {
                    socket_->abort(); // Half a file must not look complete.
                    return;
                }
                break;
            }
            socket_->write(piece);
        }
        if (sending_.isOpen()) {
            return;
        }
        answering_ = false;
        body_.clear();
        if (closeAfter_) {
            socket_->disconnectFromHost();
        } else if (socket_->bytesAvailable() > 0) {
            QTimer::singleShot(0, this, [this]() { Read(); });
        }
    }

    VaultServer& server_;
    QTcpSocket* socket_;
    QTimer quiet_;
    QByteArray header_;
    QByteArray method_;
    QByteArray target_;
    QByteArray token_;
    QByteArray body_;
    qint64 left_ = 0;
    bool inBody_ = false;
    bool isUpload_ = false;
    bool isWeb_ = false; // For a web browser, without a password
    bool answering_ = false;
    bool closeAfter_ = false;
    QFile upload_;
    QCryptographicHash hash_{QCryptographicHash::Sha256};
    QFile sending_;
};

VaultServer::VaultServer(const std::filesystem::path& folder, QObject* parent)
    : QObject(parent), vault_(folder), identity_(LoadOrMakeIdentity(folder)), sessions_(std::make_unique<Sessions>()), lastUse_(Now()) {
    // What was on its way when the server stopped is of no use.
    std::error_code failed;
    for (const auto& entry : std::filesystem::directory_iterator(vault_.IncomingFolder(), failed)) {
        std::filesystem::remove(entry.path(), failed);
    }
    DeleteOldViews();
    auto* hourly = new QTimer(this);
    connect(hourly, &QTimer::timeout, this, &VaultServer::DeleteOldViews);
    hourly->start(std::chrono::hours(1));
}

VaultServer::~VaultServer() {
    // Each of them counts itself out, so they go while the count is still there.
    for (auto* child : findChildren<QObject*>(Qt::FindDirectChildrenOnly)) {
        if (auto* connection = dynamic_cast<Connection*>(child)) {
            delete connection;
        }
    }
}

void VaultServer::DeleteOldViews() {
    try {
        vault_.DeleteOldViews(Now());
    } catch (const VaultError& problem) {
        qWarning("Old shared views could not be deleted: %s", problem.what()); // The next hour tries again.
    }
}

void VaultServer::Listen(int port, bool network) {
    auto* server = new QSslServer(this);
    QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
    configuration.setLocalCertificate(identity_.certificate);
    configuration.setPrivateKey(identity_.key);
    configuration.setPeerVerifyMode(QSslSocket::VerifyNone); // Users sign in with a password.
    configuration.setProtocol(QSsl::TlsV1_2OrLater);
    server->setSslConfiguration(configuration);
    server->setHandshakeTimeout(10000);
    server_ = server;
    connect(server_, &QTcpServer::pendingConnectionAvailable, this, &VaultServer::Accept);
    if (!server_->listen(network ? QHostAddress(QHostAddress::Any) : QHostAddress(QHostAddress::LocalHost), static_cast<quint16>(port))) {
        throw VaultError("The server could not start on port " + std::to_string(port) + ": " + server_->errorString().toStdString());
    }
}

int VaultServer::Port() const {
    return server_ ? server_->serverPort() : 0;
}

qint64 VaultServer::IdleSeconds() const {
    return Now() - lastUse_;
}

void VaultServer::Accept() {
    while (auto* socket = server_->nextPendingConnection()) {
        if (connections_ >= kMostConnections) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        new Connection(*this, socket); // Deletes itself when it ends
    }
}

} // namespace spark3d::services::pdm
