#include "spark3d/services/pdm/file_search.hpp"

#include "spark3d/package/json_numbers.hpp"
#include "workspace_files.hpp"

#include <QLocale>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>

namespace spark3d::services::pdm {

namespace {

using files::KeyOf;
using nlohmann::json;

constexpr std::int64_t kDay = 24 * 60 * 60;

/// The number that a text starts with, also after a sign such as "$"
std::optional<double> NumberIn(const std::string& text) {
    const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    auto from = std::ranges::find_if(text, isDigit);
    if (from == text.end()) {
        return std::nullopt;
    }
    const auto to = std::find_if_not(from, text.end(), [&](char c) { return isDigit(c) || c == '.' || c == ','; });
    std::string digits(from, to);
    const auto comma = digits.rfind(',');
    if (digits.find('.') == std::string::npos && comma != std::string::npos && digits.size() - comma != 4) {
        digits[comma] = '.'; // "4,50"
    }
    std::erase(digits, ','); // "1,200.50"
    bool isNumber = false;
    double value = QLocale::c().toDouble(QString::fromStdString(digits), &isNumber);
    const bool isNegative = std::find(text.begin(), from, '-') != from;
    return isNumber ? std::optional(isNegative ? -value : value) : std::nullopt;
}

bool Fits(const PropertyCondition& condition, const Properties& properties) {
    const std::string name = KeyOf(condition.name);
    const auto found = std::ranges::find_if(properties, [&](const auto& each) { return KeyOf(each.first) == name; });
    const std::string value = found == properties.end() ? std::string() : found->second;
    switch (condition.compare) {
    case Compare::Contains: return KeyOf(value).find(KeyOf(condition.value)) != std::string::npos;
    case Compare::Is: return KeyOf(value) == KeyOf(condition.value);
    case Compare::IsNot: return KeyOf(value) != KeyOf(condition.value);
    case Compare::IsEmpty: return value.empty();
    case Compare::AtLeast:
    case Compare::AtMost: break;
    }
    const auto here = NumberIn(value);
    const auto wanted = NumberIn(condition.value);
    return here && wanted && (condition.compare == Compare::AtLeast ? *here >= *wanted : *here <= *wanted);
}

json ToJson(const FileSearch& search) {
    json conditions = json::array();
    for (const auto& [name, compare, value] : search.conditions) {
        conditions.push_back({{"name", name}, {"compare", static_cast<int>(compare)}, {"value", value}});
    }
    json states = json::array();
    for (const State state : search.states) {
        states.push_back(static_cast<int>(state));
    }
    return {{"name", search.name}, {"text", search.text},     {"conditions", conditions},           {"states", states},
            {"type", search.type}, {"person", search.person}, {"role", static_cast<int>(search.role)}, {"days", search.days}};
}

FileSearch FromJson(const json& from) {
    FileSearch search;
    search.name = from.at("name").get<std::string>();
    search.text = from.value("text", std::string());
    for (const auto& each : from.value("conditions", json::array())) {
        const int compare = package::WholeNumber(each, "compare", -1);
        if (compare >= 0 && compare <= static_cast<int>(Compare::AtMost)) {
            search.conditions.push_back({each.at("name").get<std::string>(), static_cast<Compare>(compare), each.value("value", std::string())});
        }
    }
    for (const auto& each : from.value("states", json::array())) {
        if (const int state = package::WholeNumber(each); state >= 0 && state <= static_cast<int>(State::Obsolete)) {
            search.states.insert(static_cast<State>(state));
        }
    }
    search.type = from.value("type", std::string());
    search.person = from.value("person", std::string());
    search.role = package::WholeNumber(from, "role", 0) == 1 ? FileSearch::Person::HasIt : FileSearch::Person::ChangedIt;
    search.days = std::max(0, package::WholeNumber(from, "days", 0));
    return search;
}

} // namespace

bool FileSearch::IsEmpty() const {
    return text.empty() && conditions.empty() && states.empty() && type.empty() && person.empty() && days == 0;
}

bool Matches(const FileSearch& search, const FileInfo& file, std::int64_t now) {
    if (!search.states.empty() && !search.states.contains(file.state)) {
        return false;
    }
    if (!search.type.empty()) {
        const auto type = file.properties.find(kTypeProperty);
        if ((type == file.properties.end() ? std::string(kOtherType) : type->second) != search.type) {
            return false;
        }
    }
    if (!search.person.empty() && KeyOf(search.role == FileSearch::Person::HasIt ? file.checkedOutBy : file.changedBy) != KeyOf(search.person)) {
        return false;
    }
    if (search.days > 0 && file.changedAt < now - search.days * kDay) {
        return false;
    }
    return std::ranges::all_of(search.conditions, [&](const PropertyCondition& condition) { return Fits(condition, file.properties); });
}

std::string ToText(const std::vector<FileSearch>& searches) {
    json all = json::array();
    for (const auto& search : searches) {
        all.push_back(ToJson(search));
    }
    return all.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::vector<FileSearch> SearchesFrom(const std::string& text) {
    std::vector<FileSearch> searches;
    const json all = json::parse(text, nullptr, false);
    if (all.is_array()) {
        for (const auto& each : all) {
            try {
                searches.push_back(FromJson(each));
            } catch (const std::exception&) {
                continue; // From another version of the program
            }
        }
    }
    return searches;
}

} // namespace spark3d::services::pdm
