#pragma once

#include "spark3d/services/pdm/vault.hpp"

#include <QByteArray>
#include <QHash>
#include <QString>

#include <filesystem>
#include <functional>
#include <string>

/// The part of the server that is for web browsers.
namespace spark3d::services::pdm {

/// Why the server does not do what it was asked, with the number that HTTP has for it.
struct Refusal {
    int status = 400;
    QString text;
};

struct WebRequest {
    QByteArray method;
    QByteArray target;
    QByteArray body;
};
/// A text, or a file when there is one.
struct WebAnswer {
    int status = 200;
    QByteArray type;
    QByteArray text{};
    std::filesystem::path file{};
};

[[nodiscard]] bool IsForBrowser(const QByteArray& target);
/// Another web site may lead here with a link, but it may not read or send anything. Throws Refusal. The names of the
/// fields are in lower case.
void CheckBrowser(const QHash<QByteArray, QByteArray>& fields);
/// Views that someone has shared, by their secret links. This needs no password. `mayComment` counts the comments of the
/// sender. Throws Refusal and VaultError.
[[nodiscard]] WebAnswer AnswerSharedView(Vault& vault, const WebRequest& request, const std::function<bool()>& mayComment);


/// The page that shows the vault to its users, and its files. What it shows, it asks for with commands and a password.
[[nodiscard]] WebAnswer AnswerVaultPage(const WebRequest& request);
inline constexpr const char* kBrowserCommands = "/vault-api/";
inline constexpr const char* kBrowserContents = "/vault-content/";
/// Whether the page may send this command. Everything about users, settings and check-outs stays with SPARK3D.
[[nodiscard]] bool IsCommandForBrowser(const std::string& command);

} // namespace spark3d::services::pdm
