#pragma once

#include "mail_sender.hpp"
#include "spark3d/services/pdm/reviews.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <nlohmann/json.hpp>

#include <QObject>
#include <QString>

#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// Tells people by e-mail what newly waits for them in the vault. The account and the addresses are in a file of the server
/// that only its owner can read. They are not in the vault, so no backup and no other computer has them.
class MailNotices final : public QObject {
    Q_OBJECT

public:
    MailNotices(Vault& vault, const std::filesystem::path& folder, QObject* parent);

    /// Answers the commands about mail, or returns nothing for another one. Throws VaultError.
    [[nodiscard]] std::optional<nlohmann::json> Run(const Vault::User& user, const std::string& command, const nlohmann::json& request);
    /// Sends one mail to everyone for whom something new waits.
    void Look();
    /// Something is still to be sent, also when nobody uses the vault.
    [[nodiscard]] bool IsBehind() const { return waitUntil_ != 0 || !letters_.empty() || sender_.IsBusy(); }

private:
    struct Reader {
        std::string address;
        std::set<std::string> told; // What waits and was in a mail already
    };
    struct Letter {
        Mail mail;
        std::string user;           // Empty for a test
        std::set<std::string> told; // What is known to the user once it is sent
    };
    [[nodiscard]] std::vector<Task> TasksOf(const Vault::User& user);
    [[nodiscard]] MailState StateFor(const Vault::User& user) const;
    [[nodiscard]] Mail MailAbout(const std::vector<Task>& tasks, const std::string& to) const;
    void SetAddress(const Vault::User& user, const std::string& address);
    void SetAccount(const Vault::User& user, MailAccount account);
    void Test(const Vault::User& user);
    void SendNext();
    void Take(const Letter& letter, const MailSender::Result& result);
    void Store() const;

    Vault& vault_;
    QString file_;
    MailAccount account_;
    std::map<std::string, Reader> readers_; // By the name of the user
    std::deque<Letter> letters_;
    MailSender sender_;
    QString problem_;
    std::int64_t lastSent_ = 0;
    std::int64_t waitUntil_ = 0; // After a problem
};

} // namespace spark3d::services::pdm
