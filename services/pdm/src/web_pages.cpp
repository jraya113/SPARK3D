#include "web_pages.hpp"

#include "wire.hpp"

#include <QFile>
#include <QList>

#include <optional>
#include <set>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void LoadWebPage() {
    Q_INIT_RESOURCE(web);
}

namespace spark3d::services::pdm {

using json = nlohmann::json;

namespace {

WebAnswer Page(const QByteArray& name, const QByteArray& type, int status = 200) {
    LoadWebPage();
    QFile file(QStringLiteral(":/spark3d/pdm/web/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly)) {
        throw VaultError("The page is missing in this version of the server.");
    }
    return {status, type, file.readAll()};
}

WebAnswer Comments(const SharedView& view) {
    const json content{{"name", view.name}, {"author", view.author}, {"time", view.time}, {"comments", view.comments}};
    return {200, "application/json", QByteArray::fromStdString(content.dump(-1, ' ', false, json::error_handler_t::replace))};
}

WebAnswer AddComment(Vault& vault, const std::string& token, const SharedView& view, const QByteArray& body) {
    const json request = json::parse(body.constBegin(), body.constEnd());
    ViewComment comment;
    comment.name = request.value("name", "");
    comment.text = request.value("text", "");
    comment.mark = request.value("mark", "");
    vault.AddViewComment(token, comment);
    return Comments(vault.FindSharedView(token).value_or(view));
}

} // namespace

bool IsForBrowser(const QByteArray& target) {
    return target == "/" || target == "/vault" || target.startsWith("/view/") || target.startsWith("/view-files/") || target.startsWith("/vault-files/") ||
           target.startsWith(kBrowserCommands) || target.startsWith(kBrowserContents);
}

void CheckBrowser(const QHash<QByteArray, QByteArray>& fields) {
    const QByteArray site = fields.value("sec-fetch-site", "none");
    const bool isPage = fields.value("sec-fetch-mode") == "navigate";
    const QByteArray origin = fields.value("origin");
    if ((site != "none" && site != "same-origin" && !isPage) || (!origin.isEmpty() && origin != "https://" + fields.value("host"))) {
        throw Refusal{403, QStringLiteral("Open this page with its own link.")};
    }
}

WebAnswer AnswerSharedView(Vault& vault, const WebRequest& request, const std::function<bool()>& mayComment) {
    const bool isGet = request.method == "GET";
    if (isGet && request.target.startsWith("/view-files/")) {
        const QByteArray name = request.target.mid(12);
        if (name != "scene.js" && name != "viewer.js" && name != "viewer.css") {
            throw Refusal{404, QStringLiteral("There is no such page.")};
        }
        return Page(name, name.endsWith("js") ? "text/javascript; charset=utf-8" : "text/css; charset=utf-8");
    }
    const QList<QByteArray> parts = request.target.split('/'); // "", "view", the secret, and what of it
    const std::string token = parts.value(2).toStdString();
    const auto view = token.size() == 64 ? vault.FindSharedView(token) : std::nullopt;
    const QByteArray what = parts.size() == 3 ? QByteArray("page") : parts.size() == 4 ? parts[3] : QByteArray();
    if (!view) {
        if (isGet && what == "page") {
            return Page("gone.html", "text/html; charset=utf-8", 404);
        }
        throw Refusal{404, QStringLiteral("This view is no longer shared.")};
    }
    if (isGet && what == "page") {
        return Page("viewer.html", "text/html; charset=utf-8");
    }
    if (isGet && what == "model") {
        return {200, "application/octet-stream", {}, vault.SharedViewPath(token)};
    }
    if (isGet && what == "comments") {
        return Comments(*view);
    }
    if (request.method == "POST" && what == "comments") {
        if (!mayComment()) {
            throw Refusal{429, QStringLiteral("That was a lot of comments. Wait a minute and try again.")};
        }
        return AddComment(vault, token, *view, request.body);
    }
    throw Refusal{404, QStringLiteral("There is no such page.")};
}

WebAnswer AnswerVaultPage(const WebRequest& request) {
    if (request.method == "GET") {
        if (request.target == "/" || request.target == "/vault") {
            return Page("vault.html", "text/html; charset=utf-8");
        }
        if (request.target == "/vault-files/vault.js") {
            return Page("vault.js", "text/javascript; charset=utf-8");
        }
        if (request.target == "/vault-files/vault.css") {
            return Page("vault.css", "text/css; charset=utf-8");
        }
    }
    throw Refusal{404, QStringLiteral("There is no such page.")};
}

bool IsCommandForBrowser(const std::string& command) {
    static const std::set<std::string> kCommands{"about", "sign-in", "sign-out", "folders", "files-in", "files", "search", "details",
                                                 "pictures", "parts-list", "where-used", "checked-out", "notes", "add-note", "finish-note",
                                                 "tasks", "orders", "order", "move-order", "set-state"};
    return kCommands.contains(command);
}

} // namespace spark3d::services::pdm
