#include "spark3d/services/pdm/vault_settings.hpp"

#include <algorithm>

namespace spark3d::services::pdm {

namespace {

constexpr char kDigit = '#';
constexpr std::size_t kMostDigits = 12;

struct Pattern {
    std::string before;
    std::size_t digits = 0;
    std::string after;
};

Pattern Split(const std::string& pattern) {
    const auto first = std::min(pattern.find(kDigit), pattern.size());
    const auto end = std::min(pattern.find_first_not_of(kDigit, first), pattern.size());
    return {pattern.substr(0, first), end - first, pattern.substr(end)};
}

} // namespace

std::optional<std::string> PatternProblem(const std::string& pattern) {
    if (pattern.empty()) {
        return std::nullopt;
    }
    const auto [before, digits, after] = Split(pattern);
    if (digits == 0) {
        return "The pattern needs a # for each digit, such as P-#####.";
    }
    if (after.find(kDigit) != std::string::npos) {
        return "All # of the pattern have to stand together.";
    }
    if (digits > kMostDigits || pattern.size() > 60) {
        return "The pattern is too long.";
    }
    if (pattern.front() == ' ' || pattern.back() == ' ' || pattern.front() == '=' || // A formula in the properties of a part
        std::ranges::any_of(pattern, [](unsigned char c) { return c < 0x20 || c == 0x7F; })) {
        return "The pattern cannot begin or end with a space or begin with =.";
    }
    return std::nullopt;
}

std::string NumberFor(const std::string& pattern, std::int64_t number) {
    const auto [before, digits, after] = Split(pattern);
    std::string text = std::to_string(number);
    if (text.size() < digits) {
        text.insert(0, digits - text.size(), '0');
    }
    return before + text + after;
}

bool FitsPattern(const std::string& pattern, const std::string& number) {
    const auto [before, digits, after] = Split(pattern);
    if (digits == 0 || number.size() < pattern.size() || !number.starts_with(before) || !number.ends_with(after)) {
        return false;
    }
    const std::string middle = number.substr(before.size(), number.size() - before.size() - after.size());
    return middle.find_first_not_of("0123456789") == std::string::npos;
}

} // namespace spark3d::services::pdm
