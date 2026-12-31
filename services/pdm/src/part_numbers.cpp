#include "spark3d/services/pdm/vault_settings.hpp"

#include <QString>

#include <algorithm>
#include <set>

namespace spark3d::services::pdm {

namespace {

constexpr char kDigit = '#';
constexpr std::size_t kMostDigits = 12;
constexpr std::size_t kMostRules = 50; // For numbers, and states
constexpr std::size_t kLongestUser = 400; // Bytes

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

std::optional<std::string> ProblemWith(const NumberScheme& numbers) {
    if (numbers.next < 1 || numbers.next > 999'999'999'999) {
        return "The next number has to be 1 or more.";
    }
    return PatternProblem(numbers.pattern);
}

std::optional<std::string> ProblemWith(const std::vector<Stage>& stages) {
    const auto keyOf = [](const std::string& name) { return QString::fromStdString(name).toLower(); };
    std::set<QString> names;
    for (const State state : {State::InWork, State::InReview, State::Released, State::Obsolete}) {
        names.insert(keyOf(NameOf(state)));
    }
    for (const auto& [name, state, role] : stages) {
        const bool isClean = !name.empty() && name.size() <= 160 && name.front() != ' ' && name.back() != ' ' &&
                             std::ranges::none_of(name, [](unsigned char c) { return c < 0x20 || c == 0x7F; });
        if (!isClean || !names.insert(keyOf(name)).second) {
            return "Each state needs a short name of its own.";
        }
        if (state < State::InWork || state > State::Obsolete || role < Role::Editor || role > Role::Administrator) {
            return "There is no such state or role.";
        }
    }
    return std::nullopt;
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

std::optional<std::string> SettingsProblem(const VaultSettings& settings) {
    if (settings.numberRules.size() > kMostRules || settings.stages.size() > kMostRules) {
        return "These are too many patterns or states.";
    }
    if (settings.maker.size() > kLongestUser) {
        return "This name is too long.";
    }
    if (const auto problem = ProblemWith(settings.numbers)) {
        return problem;
    }
    std::set<std::string> patterns{settings.numbers.pattern};
    for (const auto& [numbers, type, folder] : settings.numberRules) {
        if (const auto problem = ProblemWith(numbers)) {
            return problem;
        }
        if (numbers.pattern.empty() || !patterns.insert(numbers.pattern).second) {
            return "Each pattern for part numbers has to be a different one.";
        }
        if (!type.empty() && type != kPartType && type != kAssemblyType) {
            return "There is no such type of a file.";
        }
    }
    return ProblemWith(settings.stages);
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
