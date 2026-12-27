#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <QByteArray>
#include <QString>
#include <QUrl>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <vector>

class QNetworkReply;
class QNetworkRequest;

namespace spark3d::services::pdm {

/// What Google calls a client: the program as Google knows it. The user makes it in a Google Cloud project of their own.
struct GoogleClient {
    std::string id;
    std::string secret;

    /// Reads the file that Google gives for a client of the type "Desktop app". Throws VaultError.
    [[nodiscard]] static GoogleClient Read(const std::filesystem::path& file);
};

/// Where Google answers. Tests use a stand-in.
struct GoogleAddresses {
    QUrl signIn{QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth")};
    QUrl token{QStringLiteral("https://oauth2.googleapis.com/token")};
    QUrl code{QStringLiteral("https://oauth2.googleapis.com/device/code")};
    QUrl drive{QStringLiteral("https://www.googleapis.com/drive/v3")};
    QUrl upload{QStringLiteral("https://www.googleapis.com/upload/drive/v3")};

    /// Google itself, unless the environment names a stand-in on this computer.
    [[nodiscard]] static GoogleAddresses Current();
};

/// Lets the user sign in with their web browser. `open` shows the page, and `stopped` ends the waiting. Returns the
/// token that opens the Google Drive from now on: a secret. SPARK3D only sees files that it made itself.
[[nodiscard]] std::string SignInToGoogle(const GoogleClient& client, const GoogleAddresses& addresses, const std::function<void(const QUrl&)>& open,
                                         const std::function<bool()>& stopped);

/// The same for a phone or tablet: `show` gets a page of Google and a code, which the user types there, on this device or
/// on another one. The client has the type "TVs and Limited Input devices".
[[nodiscard]] std::string SignInToGoogleWithCode(const GoogleClient& client, const GoogleAddresses& addresses,
                                                 const std::function<void(const QUrl& page, const QString& code)>& show, const std::function<bool()>& stopped);

/// The files of SPARK3D in one Google Drive. Belongs to one thread. Throws VaultError.
class GoogleDrive {
public:
    struct Item {
        std::string id;
        std::string name;
        std::string created;                       // Such as "2026-01-31T12:00:00.000Z"
        std::map<std::string, std::string> labels; // Only SPARK3D sees them.
        std::int64_t size = 0;
        std::string hash; // The SHA-256 that Google computed. Empty when it did not say
    };
    using Progress = std::function<void(std::int64_t done, std::int64_t all)>;

    GoogleDrive(GoogleClient client, std::string token, GoogleAddresses addresses);
    ~GoogleDrive();
    GoogleDrive(const GoogleDrive&) = delete;
    GoogleDrive& operator=(const GoogleDrive&) = delete;

    /// The mail address of the account, to show it.
    [[nodiscard]] std::string Account();
    /// IDs for files to come.
    [[nodiscard]] std::vector<std::string> NewIds(int count);
    /// Files that have this label, without those in the bin. `parent` can be empty.
    [[nodiscard]] std::vector<Item> Find(const std::string& label, const std::string& value, const std::string& parent);
    [[nodiscard]] std::string MakeFolder(const std::string& name, const std::map<std::string, std::string>& labels);
    /// Puts a file or folder into the bin, where the user can still get it back.
    void Bin(const std::string& id);
    /// Whether it lies in the bin. Nothing when there is no such file.
    [[nodiscard]] std::optional<bool> IsBinned(const std::string& id);

    /// Makes a small file with an ID from NewIds. False when a file with this ID exists already: Google Drive lets only
    /// one of several devices win.
    [[nodiscard]] bool Make(const std::string& id, const std::string& parent, const std::string& name,
                            const std::map<std::string, std::string>& labels, const std::string& text);
    /// The contents of small files, several at a time. Nothing for those that do not exist.
    [[nodiscard]] std::vector<std::optional<std::string>> Read(const std::vector<std::string>& ids);

    /// Stores a file and compares what arrived with `hash`. Goes on after a lost connection.
    [[nodiscard]] Item Upload(const std::filesystem::path& file, const std::string& parent, const std::string& hash, const Progress& progress);
    void Download(const std::string& id, const std::string& hash, const std::filesystem::path& file, const Progress& progress);

    /// Ends what is waiting, from any thread, or allows it again.
    void SetCancelled(bool cancelled) noexcept { cancelled_ = cancelled; }

private:
    struct Network;
    struct Answer {
        int status = 0; // 0 without an answer
        QByteArray body;
        QString trouble; // Of the network
    };
    using Start = std::function<QNetworkReply*()>;

    [[nodiscard]] QNetworkRequest Request(const QUrl& url);
    void Renew(); // The access, which lasts for an hour
    void Wait(QNetworkReply& reply) const;
    void Pause(int milliseconds) const;
    /// Sends, and again after a short trouble. Answers with these numbers are returned, others are thrown.
    Answer Send(const Start& start, const std::vector<int>& accepted);
    [[noreturn]] void Refuse(const Answer& answer) const;
    [[nodiscard]] static nlohmann::json Parse(const Answer& answer);

    GoogleClient client_;
    std::string token_;
    GoogleAddresses addresses_;
    std::atomic<bool> cancelled_{false};
    std::unique_ptr<Network> network_;
};

} // namespace spark3d::services::pdm
