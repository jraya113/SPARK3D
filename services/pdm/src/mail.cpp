#include "spark3d/services/pdm/mail.hpp"

#include <algorithm>
#include <string_view>

namespace spark3d::services::pdm {

namespace {

constexpr std::size_t kLongest = 254; // Of an address, and of a name of a computer
constexpr int kLastPort = 65535;

bool IsOf(std::string_view text, std::string_view also) {
    return std::ranges::all_of(text, [also](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || also.find(c) != std::string_view::npos;
    });
}

} // namespace

bool IsMailAddress(const std::string& text) {
    const auto at = text.find('@');
    if (at == std::string::npos || at == 0 || at + 1 == text.size() || text.size() > kLongest) {
        return false;
    }
    // No sign that means something in a mail or to its server
    const std::string_view name = std::string_view(text).substr(0, at);
    const std::string_view place = std::string_view(text).substr(at + 1);
    return IsOf(name, "!#$%&'*+-/=?^_`{|}~.") && IsOf(place, "-.") && !place.starts_with('.') && !place.ends_with('.');
}

std::optional<std::string> AccountProblem(const MailAccount& account) {
    if (account.host.empty() || account.host.size() > kLongest || !IsOf(account.host, "-.:")) {
        return "Enter the name of the mail server, such as smtp.example.com.";
    }
    if (account.port < 1 || account.port > kLastPort) {
        return "Enter the port of the mail server, mostly 587 or 465.";
    }
    if (!IsMailAddress(account.sender)) {
        return "Enter the address that the mail comes from, such as vault@example.com.";
    }
    if (account.user.size() > kLongest || account.password.size() > 1000) {
        return "The user name or the password is too long.";
    }
    return std::nullopt;
}

} // namespace spark3d::services::pdm
