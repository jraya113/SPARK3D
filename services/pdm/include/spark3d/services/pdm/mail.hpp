#pragma once

#include <cstdint>
#include <optional>
#include <string>

/// E-mail about what waits for someone in the vault. Only a server sends it, and only after an administrator gave it an account.
namespace spark3d::services::pdm {

inline constexpr int kMailPort = 587;
inline constexpr int kDirectMailPort = 465;

/// The account that the server sends with.
struct MailAccount {
    bool isOn = false;
    std::string host;
    int port = kMailPort;
    bool isDirect = false; // Encrypted from the first byte on, as at port 465. Otherwise it is turned on before anything is sent
    std::string user;     // Empty when the mail server asks for no name
    std::string password; // Only ever sent to the vault, which never gives it out
    std::string sender;   // The address that the mail comes from
    bool isBrief = false; // Leaves out the names of files, people and comments

    bool operator==(const MailAccount&) const = default;
};
/// Why the server cannot use this account, or nothing.
[[nodiscard]] std::optional<std::string> AccountProblem(const MailAccount& account);
/// Whether this is a plain address such as anna@example.com, without a name or anything else around it.
[[nodiscard]] bool IsMailAddress(const std::string& text);

struct MailState {
    bool isOn = false;       // The server sends mail.
    std::string address;     // Where the user gets it. Empty: nowhere
    MailAccount account{};   // Without the password. Only for administrators, as the rest
    bool hasPassword = false;
    bool isSending = false;
    std::string problem{};   // Why the last mail did not go out. Empty when it did
    std::int64_t lastSent = 0;
};

} // namespace spark3d::services::pdm
