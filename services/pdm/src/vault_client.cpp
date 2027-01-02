#include "spark3d/services/pdm/vault_client.hpp"

#include "spark3d/services/pdm/vault_server.hpp"
#include "wire.hpp"

#include <QEventLoop>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSslConfiguration>
#include <QSslError>
#include <QTimer>
#include <QUrl>

#include <utility>

namespace spark3d::services::pdm {

using json = nlohmann::json;

namespace {

constexpr int kQuietMs = 30000;
constexpr const char* kStranger = "stranger"; // Set on a reply whose server showed another certificate

QString NameOfFile(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

QUrl UrlOf(const ServerAddress& address, const QString& path) {
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(address.host);
    url.setPort(address.port);
    url.setPath(path);
    return url;
}

} // namespace

struct VaultClient::Network {
    QNetworkAccessManager manager;
};

std::optional<ServerAddress> ParseAddress(const QString& text) {
    const QUrl url(QStringLiteral("https://") + text.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.path().isEmpty() || url.hasQuery() || url.hasFragment() || !url.userInfo().isEmpty()) {
        return std::nullopt;
    }
    return ServerAddress{url.host(), url.port(kDefaultPort), {}};
}

QString ToText(const ServerAddress& address) {
    QString text = address.host;
    if (text.contains(QLatin1Char(':'))) {
        text = QLatin1Char('[') + text + QLatin1Char(']');
    }
    if (address.port != kDefaultPort) {
        text += QLatin1Char(':') + QString::number(address.port);
    }
    return text;
}

VaultClient::VaultClient(ServerAddress address) : address_(std::move(address)), network_(std::make_unique<Network>()) {
    // A proxy is for the internet, and the server is on the user's own network.
    network_->manager.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    network_->manager.setAutoDeleteReplies(false);
    network_->manager.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
}

VaultClient::VaultClient(std::unique_ptr<VaultChannel> channel) : channel_(std::move(channel)) {}

VaultClient::~VaultClient() = default;

void VaultClient::SetCancelled(bool cancelled) noexcept {
    cancelled_ = cancelled;
    if (channel_) {
        channel_->SetCancelled(cancelled);
    }
}

QString Fingerprint(const QSslCertificate& certificate) {
    if (certificate.isNull()) {
        return {};
    }
    const QString hex = QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex()).toUpper();
    QString text;
    for (qsizetype i = 0; i < hex.size(); i += 4) {
        if (i > 0) {
            text += QLatin1Char(' ');
        }
        text += hex.mid(i, 4);
    }
    return text;
}

QString VaultClient::AskFingerprint(const ServerAddress& address) {
    QSslSocket socket;
    socket.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    socket.setPeerVerifyMode(QSslSocket::QueryPeer);
    QEventLoop loop;
    QObject::connect(&socket, &QSslSocket::sslErrors, &socket, [&socket](const QList<QSslError>&) { socket.ignoreSslErrors(); });
    QObject::connect(&socket, &QSslSocket::encrypted, &loop, &QEventLoop::quit);
    QObject::connect(&socket, &QAbstractSocket::errorOccurred, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    socket.connectToHostEncrypted(address.host, static_cast<quint16>(address.port));
    loop.exec();
    const QString fingerprint = socket.isEncrypted() ? Fingerprint(socket.peerCertificate()) : QString();
    const QString reason = socket.errorString();
    socket.abort();
    if (fingerprint.isEmpty()) {
        throw VaultError("No Spark Vault server answers at " + ToText(address).toStdString() + ". " + reason.toStdString(), VaultError::Kind::Connection);
    }
    return fingerprint;
}

void VaultClient::Wait(QNetworkReply& reply) {
    // The server signs its own certificate. What counts is that it is the one that the user accepted.
    const auto isKnown = [this, &reply]() {
        const bool same = Fingerprint(reply.sslConfiguration().peerCertificate()) == address_.fingerprint && !address_.fingerprint.isEmpty();
        if (!same) {
            reply.setProperty(kStranger, true);
        }
        return same;
    };
    QObject::connect(&reply, &QNetworkReply::sslErrors, &reply, [&reply, isKnown](const QList<QSslError>&) {
        if (isKnown()) {
            reply.ignoreSslErrors();
        }
    });
    QObject::connect(&reply, &QNetworkReply::encrypted, &reply, [&reply, isKnown]() {
        if (!isKnown()) {
            reply.abort(); // Before anything is sent
        }
    });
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

void VaultClient::Check(QNetworkReply& reply, const std::string& body) {
    if (reply.property(kStranger).toBool()) {
        throw VaultError("The server at " + ToText(address_).toStdString() +
                             " is not the one that you connected to before: it shows another certificate. Ask whoever runs the server before you accept it.",
                         VaultError::Kind::Certificate);
    }
    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 200 && reply.error() == QNetworkReply::NoError) {
        return;
    }
    if (cancelled_) {
        throw VaultError("Cancelled.");
    }
    if (status == 0 || status == 200) {
        throw VaultError("The connection to the Spark Vault server at " + ToText(address_).toStdString() + " failed. " + reply.errorString().toStdString(),
                         VaultError::Kind::Connection);
    }
    const json answer = json::parse(body, nullptr, false);
    const std::string reason = answer.is_object() ? answer.value("error", std::string()) : std::string();
    throw VaultError(reason.empty() ? "The server answered with the error " + std::to_string(status) + "." : reason,
                     status == 401 ? VaultError::Kind::SignIn : VaultError::Kind::Refused);
}

json VaultClient::Call(const char* command, const json& request) {
    if (channel_) {
        return channel_->Call(command, request);
    }
    QNetworkRequest http(UrlOf(address_, QStringLiteral("/api/") + QLatin1String(command)));
    http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    http.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(token_));
    http.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    http.setTransferTimeout(kQuietMs);
    const std::unique_ptr<QNetworkReply> reply(network_->manager.post(http, QByteArray::fromStdString(request.dump())));
    Wait(*reply);
    const std::string body = reply->readAll().toStdString();
    Check(*reply, body);
    json answer = json::parse(body, nullptr, false);
    if (answer.is_discarded()) {
        throw VaultError("The answer of the server cannot be read.", VaultError::Kind::Connection);
    }
    return answer;
}

namespace {

/// Reads an answer. A server of another version could leave something out or name it differently.
template <typename T>
T As(const json& answer) {
    try {
        return answer.get<T>();
    } catch (const json::exception&) {
        throw VaultError("The answer of the server cannot be read. Spark Designer and the server may have different versions.");
    }
}

template <typename T>
T Field(const json& answer, const char* name) {
    const auto found = answer.is_object() ? answer.find(name) : answer.end();
    return found == answer.end() ? T{} : As<T>(*found);
}

json WithPassword(const UserInfo& user, const std::string& password) {
    json request = user;
    request["password"] = password;
    return request;
}

} // namespace

VaultClient::About VaultClient::Connect() {
    const json about = Call("about", json::object());
    if (Field<std::string>(about, "program") != "SPARK3D PDM") {
        throw VaultError("This is not a Spark Vault server of Spark Designer.", VaultError::Kind::Connection);
    }
    const About found{Field<std::string>(about, "name"), Field<std::string>(about, "id"), Field<std::string>(about, "version"), Field<bool>(about, "cloud")};
    if (Field<int>(about, "protocol") != kProtocol) {
        throw VaultError("The server runs version " + found.version + " of Spark Designer, which does not fit to this one. Use the same version on both.",
                         VaultError::Kind::Connection);
    }
    if (const auto problem = NameProblem(found.name)) { // A folder gets this name.
        throw VaultError(*problem);
    }
    return found;
}

VaultClient::User VaultClient::SignIn(const std::string& name, const std::string& password) {
    const json answer = Call("sign-in", {{"user", name}, {"password", password}});
    token_ = Field<std::string>(answer, "token");
    user_ = {Field<std::string>(answer, "user"), Field<Role>(answer, "role")};
    return user_;
}

void VaultClient::SignOut() {
    if (!token_.empty()) {
        Call("sign-out", json::object());
        token_.clear();
    }
}

std::vector<FolderInfo> VaultClient::Folders() { return As<std::vector<FolderInfo>>(Call("folders", json::object())); }
std::vector<FileInfo> VaultClient::FilesIn(Id folder) { return As<std::vector<FileInfo>>(Call("files-in", {{"folder", folder}})); }
std::vector<FileInfo> VaultClient::Files(const std::vector<Id>& files) { return As<std::vector<FileInfo>>(Call("files", {{"files", files}})); }
std::vector<FileInfo> VaultClient::FilesAt(const std::vector<std::string>& paths) { return As<std::vector<FileInfo>>(Call("files-at", {{"paths", paths}})); }
std::vector<FileInfo> VaultClient::Search(const std::string& text) { return As<std::vector<FileInfo>>(Call("search", {{"text", text}})); }
std::vector<FileInfo> VaultClient::CheckedOutFiles() { return As<std::vector<FileInfo>>(Call("checked-out", json::object())); }
std::vector<FileInfo> VaultClient::DeletedFiles() { return As<std::vector<FileInfo>>(Call("deleted", json::object())); }
FileDetails VaultClient::Details(Id file) { return As<FileDetails>(Call("details", {{"file", file}})); }
Id VaultClient::LastChange() { return Field<Id>(Call("last-change", json::object()), "id"); }
VaultChanges VaultClient::ChangesAfter(Id change, int count) { return As<VaultChanges>(Call("changes", {{"after", change}, {"count", count}})); }
Design VaultClient::DesignOf(const std::vector<Id>& files) {
    return As<Design>(Call("design", {{"files", files}}));
}

std::vector<FetchItem> VaultClient::FetchList(const std::vector<Id>& files, int version) {
    return As<std::vector<FetchItem>>(Call("fetch-list", {{"files", files}, {"version", version}}));
}

Structure VaultClient::PartsList(Id file, int version) { return As<Structure>(Call("parts-list", {{"file", file}, {"version", version}})); }
Structure VaultClient::WhereUsed(Id file) { return As<Structure>(Call("where-used", {{"file", file}})); }
void VaultClient::StoreCounts(const std::vector<PartCounts>& counts) { Call("store-counts", {{"counts", counts}}); }
std::vector<Branch> VaultClient::Branches() { return As<std::vector<Branch>>(Call("branches", json::object())); }
std::vector<BranchFile> VaultClient::FilesOfBranch(Id branch) { return As<std::vector<BranchFile>>(Call("branch-files", {{"branch", branch}})); }
Id VaultClient::StartBranch(const std::string& name, const std::vector<Id>& files) {
    return Field<Id>(Call("start-branch", {{"name", name}, {"files", files}}), "id");
}
void VaultClient::AddToBranch(Id branch, const std::vector<Id>& files) { Call("add-to-branch", {{"branch", branch}, {"files", files}}); }
void VaultClient::TakeOver(Id branch, const BranchChoice& choice, const std::string& comment) {
    Call("take-over", {{"branch", branch}, {"take", choice.take}, {"leave", choice.leave}, {"comment", comment}});
}
void VaultClient::DropBranch(Id branch) { Call("drop-branch", {{"branch", branch}}); }
std::vector<ChangeOrder> VaultClient::Orders() { return As<std::vector<ChangeOrder>>(Call("orders", json::object())); }
OrderDetails VaultClient::Order(Id order) { return As<OrderDetails>(Call("order", {{"order", order}})); }
Id VaultClient::AddOrder(const std::string& title, const std::string& reason) {
    return Field<Id>(Call("add-order", {{"title", title}, {"reason", reason}}), "id");
}
void VaultClient::RewriteOrder(Id order, const std::string& title, const std::string& reason) {
    Call("rewrite-order", {{"order", order}, {"title", title}, {"reason", reason}});
}
void VaultClient::AddToOrder(Id order, const std::vector<Id>& files, OrderAction action) {
    Call("add-to-order", {{"order", order}, {"files", files}, {"obsolete", action == OrderAction::MakeObsolete}});
}
void VaultClient::TakeFromOrder(Id order, const std::vector<Id>& files) { Call("take-from-order", {{"order", order}, {"files", files}}); }
void VaultClient::KeepOldVersion(Id order, const std::vector<Id>& assemblies, const std::string& reason) {
    Call("keep-old-version", {{"order", order}, {"files", assemblies}, {"reason", reason}});
}
void VaultClient::MoveOrder(Id order, OrderState to, const std::string& reason) { Call("move-order", {{"order", order}, {"state", to}, {"reason", reason}}); }

std::vector<Note> VaultClient::Notes(const std::vector<Id>& files) { return As<std::vector<Note>>(Call("notes", {{"files", files}})); }
Id VaultClient::AddNote(Id file, int version, const std::string& text, const std::string& marks) {
    return Field<Id>(Call("add-note", {{"file", file}, {"version", version}, {"text", text}, {"marks", marks}}), "id");
}
void VaultClient::FinishNote(Id note, bool done) { Call("finish-note", {{"note", note}, {"done", done}}); }
ItemBook VaultClient::Items(const std::vector<std::string>& numbers) { return As<ItemBook>(Call("items", {{"numbers", numbers}})); }
void VaultClient::StoreItems(const std::vector<Item>& items) { Call("store-items", {{"items", items}}); }
void VaultClient::RemoveItems(const std::vector<std::string>& numbers) { Call("remove-items", {{"numbers", numbers}}); }
void VaultClient::ChangeList(const std::string& parent, const std::vector<ListChange>& changes) { Call("change-list", {{"parent", parent}, {"changes", changes}}); }
std::vector<Task> VaultClient::Tasks() { return As<std::vector<Task>>(Call("tasks", json::object())); }
MailState VaultClient::Mail() { return As<MailState>(Call("mail", json::object())); }
void VaultClient::SetMailAddress(const std::string& address) { Call("set-mail-address", {{"address", address}}); }
void VaultClient::SetMailAccount(const MailAccount& account) { Call("set-mail-account", {{"account", account}}); }
void VaultClient::TestMail() { Call("test-mail", json::object()); }

StorageReport VaultClient::Storage() { return As<StorageReport>(Call("storage", json::object())); }
StorageReport VaultClient::CheckStorage(const Progress& progress) {
    for (StorageStep step;;) {
        step = As<StorageStep>(Call("check-storage", {{"since", step.since}}));
        if (progress) {
            progress(step.done, step.all);
        }
        if (step.done >= step.all) {
            return Storage();
        }
    }
}
Cleaned VaultClient::CleanUp() { return As<Cleaned>(Call("clean-up", json::object())); }
void VaultClient::Repair(const std::map<std::string, std::filesystem::path>& files) {
    std::vector<std::string> contents;
    for (const auto& [hash, file] : files) {
        Upload(file, hash);
        contents.push_back(hash);
    }
    Call("replace-contents", {{"contents", contents}});
}
void VaultClient::SetFollow(Id file, const std::vector<Id>& parts, Follow follow, int version) {
    Call("follow", {{"file", file}, {"parts", parts}, {"follow", follow}, {"version", version}});
}

Id VaultClient::AddFolder(Id parent, const std::string& name) { return Field<Id>(Call("add-folder", {{"folder", parent}, {"name", name}}), "id"); }
void VaultClient::RenameFolder(Id folder, const std::string& name) { Call("rename-folder", {{"folder", folder}, {"name", name}}); }
void VaultClient::DeleteFolder(Id folder) { Call("delete-folder", {{"folder", folder}}); }
void VaultClient::RenameFile(Id file, const std::string& name) { Call("rename-file", {{"file", file}, {"name", name}}); }
void VaultClient::MoveFile(Id file, Id folder) { Call("move-file", {{"file", file}, {"folder", folder}}); }
void VaultClient::DeleteFiles(const std::vector<Id>& files) { Call("delete-files", {{"files", files}}); }
void VaultClient::RestoreFile(Id file) { Call("restore-file", {{"file", file}}); }

void VaultClient::CheckOut(const std::vector<Id>& files, const std::string& computer) { Call("check-out", {{"files", files}, {"computer", computer}}); }
void VaultClient::UndoCheckOut(const std::vector<Id>& files) { Call("undo-check-out", {{"files", files}}); }
std::vector<Id> VaultClient::CommitFiles(const Commit& commit) { return As<std::vector<Id>>(Call("commit", commit)); }
void VaultClient::RollBack(Id file, int version, const std::string& comment) {
    Call("roll-back", {{"file", file}, {"version", version}, {"comment", comment}});
}
void VaultClient::SetState(const std::vector<Id>& files, State state, const std::string& comment) {
    Call("set-state", {{"files", files}, {"state", state}, {"comment", comment}});
}
void VaultClient::SetStage(const std::vector<Id>& files, const std::string& name, const std::string& comment) {
    Call("set-stage", {{"files", files}, {"stage", name}, {"comment", comment}});
}
std::vector<ArchivedFolder> VaultClient::Archive() { return As<std::vector<ArchivedFolder>>(Call("archive", json::object())); }
void VaultClient::SetArchived(Id folder, bool on) { Call("set-archived", {{"folder", folder}, {"on", on}}); }
std::vector<FolderRight> VaultClient::RightsOfFolder(Id folder) { return As<std::vector<FolderRight>>(Call("folder-rights", {{"folder", folder}})); }
void VaultClient::SetRightsOfFolder(Id folder, const std::vector<FolderRight>& rights) { Call("set-folder-rights", {{"folder", folder}, {"rights", rights}}); }
void VaultClient::Revise(const std::vector<Id>& files, const std::string& comment) { Call("revise", {{"files", files}, {"comment", comment}}); }

std::vector<UserInfo> VaultClient::Users() { return As<std::vector<UserInfo>>(Call("users", json::object())); }
void VaultClient::AddUser(const UserInfo& user, const std::string& password) { Call("add-user", WithPassword(user, password)); }
void VaultClient::ChangeUser(const UserInfo& user) { Call("change-user", user); }
void VaultClient::SetPassword(const std::string& name, const std::string& old, const std::string& password) {
    Call("set-password", {{"name", name}, {"old", old}, {"password", password}});
}
void VaultClient::StopServer() { Call("stop", json::object()); }

SharedView VaultClient::ShareView(const std::string& name, const std::string& content, int days) {
    return As<SharedView>(Call("share-view", {{"name", name}, {"content", content}, {"days", days}}));
}
std::vector<SharedView> VaultClient::SharedViews() { return As<std::vector<SharedView>>(Call("shared-views", json::object())); }
void VaultClient::DeleteSharedView(Id view) { Call("delete-shared-view", {{"view", view}}); }
void VaultClient::DeleteViewComment(Id comment) { Call("delete-view-comment", {{"comment", comment}}); }

VaultSettings VaultClient::Settings() { return As<VaultSettings>(Call("settings", json::object())); }
void VaultClient::ChangeSettings(const VaultSettings& settings) { Call("change-settings", {{"settings", settings}}); }
std::vector<std::string> VaultClient::AnnotationRules() { return As<std::vector<std::string>>(Call("annotation-rules", json::object())); }
void VaultClient::ChangeAnnotationRules(const std::vector<std::string>& before, const std::vector<std::string>& rules) {
    Call("change-annotation-rules", {{"before", before}, {"rules", rules}});
}
std::vector<std::string> VaultClient::TakeNumbers(int count, const std::string& pattern) {
    json request{{"count", count}};
    if (!pattern.empty()) {
        request["pattern"] = pattern; // Without it, older versions of SPARK3D can still follow a vault in Google Drive.
    }
    return As<std::vector<std::string>>(Call("take-numbers", request));
}
std::vector<std::string> VaultClient::UsedNumbers(const std::vector<std::string>& numbers) {
    return As<std::vector<std::string>>(Call("used-numbers", {{"numbers", numbers}}));
}
std::vector<DueRelease> VaultClient::DueReleases() { return As<std::vector<DueRelease>>(Call("due-releases", json::object())); }
void VaultClient::StoreReleaseFiles(Id file, const ReleaseSet& set, bool again) {
    Call("store-release-files", {{"file", file}, {"set", set}, {"again", again}});
}
std::map<Id, std::string> VaultClient::Pictures(const std::vector<Id>& files) {
    return As<std::map<Id, std::string>>(Call("pictures", {{"files", files}}));
}
void VaultClient::StorePictures(const std::map<std::string, std::string>& pictures) { Call("store-pictures", {{"pictures", pictures}}); }

std::vector<ShapeInfo> VaultClient::Shapes(const std::vector<std::string>& endings) {
    return As<std::vector<ShapeInfo>>(Call("shapes", {{"endings", endings}}));
}
void VaultClient::StoreShapes(const std::map<std::string, std::string>& shapes) { Call("store-shapes", {{"shapes", shapes}}); }

std::vector<std::string> VaultClient::Missing(const std::vector<std::string>& contents) {
    return As<std::vector<std::string>>(Call("missing", {{"contents", contents}}));
}

void VaultClient::Upload(const std::filesystem::path& path, const std::string& hash, const Progress& progress) {
    if (channel_) {
        channel_->Upload(path, hash, progress);
        return;
    }
    QFile file(NameOfFile(path));
    if (!file.open(QIODevice::ReadOnly)) {
        throw VaultError(file.fileName().toStdString() + " cannot be read. " + file.errorString().toStdString());
    }
    QNetworkRequest http(UrlOf(address_, QStringLiteral("/content/") + QString::fromStdString(hash)));
    http.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    http.setHeader(QNetworkRequest::ContentLengthHeader, file.size());
    http.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(token_));
    http.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    http.setTransferTimeout(kQuietMs);
    const std::unique_ptr<QNetworkReply> reply(network_->manager.put(http, &file));
    if (progress) {
        QObject::connect(reply.get(), &QNetworkReply::uploadProgress, reply.get(), [&progress](qint64 done, qint64 all) { progress(done, all); });
    }
    Wait(*reply);
    Check(*reply, reply->readAll().toStdString());
}

void VaultClient::Download(const std::string& hash, const std::filesystem::path& path, const Progress& progress) {
    if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos) {
        throw VaultError("The server sent a name that is not one of any contents.");
    }
    if (channel_) {
        channel_->Download(hash, path, progress);
        return;
    }
    QNetworkRequest http(UrlOf(address_, QStringLiteral("/content/") + QString::fromStdString(hash)));
    http.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(token_));
    http.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    http.setTransferTimeout(kQuietMs);
    QFile file(NameOfFile(path));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        throw VaultError(file.fileName().toStdString() + " cannot be written. " + file.errorString().toStdString());
    }
    std::string refusal;
    bool written = true;
    QCryptographicHash sum(QCryptographicHash::Sha256);
    const std::unique_ptr<QNetworkReply> reply(network_->manager.get(http));
    const auto take = [&]() {
        const QByteArray part = reply->readAll();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            refusal += part.toStdString();
            return;
        }
        sum.addData(part);
        if (file.write(part) != part.size()) {
            written = false;
            reply->abort();
        }
    };
    QObject::connect(reply.get(), &QNetworkReply::readyRead, reply.get(), take);
    if (progress) {
        QObject::connect(reply.get(), &QNetworkReply::downloadProgress, reply.get(), [&progress](qint64 done, qint64 all) { progress(done, all); });
    }
    try {
        Wait(*reply);
        if (written && reply->bytesAvailable() > 0) {
            take();
        }
        if (!written || !file.flush()) {
            throw VaultError(file.fileName().toStdString() + " cannot be written. " + file.errorString().toStdString());
        }
        Check(*reply, refusal);
        if (sum.result().toHex().toStdString() != hash) {
            throw VaultError("The file was damaged on the way. Try again.");
        }
    } catch (const VaultError&) {
        file.close();
        file.remove();
        throw;
    }
}

} // namespace spark3d::services::pdm
