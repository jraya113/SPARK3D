#include "spark3d/bim/building_issues.hpp"

#include "ifc_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

namespace spark3d::bim {

namespace {

using nlohmann::json;

constexpr std::string_view kLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/// A picture as text (Base64), because JSON has no bytes
std::string ToText(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        unsigned long group = 0;
        const std::size_t count = std::min<std::size_t>(3, bytes.size() - i);
        for (std::size_t k = 0; k < 3; ++k) {
            group = group << 8 | (k < count ? static_cast<unsigned char>(bytes[i + k]) : 0U);
        }
        for (std::size_t k = 0; k < 4; ++k) {
            out += k <= count ? kLetters[group >> (18 - 6 * k) & 63U] : '=';
        }
    }
    return out;
}

std::string ToBytes(std::string_view text) {
    std::string out;
    unsigned long group = 0;
    int bits = 0;
    for (const char letter : text) {
        const auto at = kLetters.find(letter);
        if (at == std::string_view::npos) {
            break;
        }
        group = (group << 6 | static_cast<unsigned long>(at)) & 0xffffffUL;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>(static_cast<unsigned char>(group >> bits & 0xffU));
        }
    }
    return out;
}

/// The texts of an issue and their names in the record
struct Field {
    const char* name;
    std::string BuildingIssue::*text;
};
constexpr std::array kFields{Field{"id", &BuildingIssue::id},
                             Field{"title", &BuildingIssue::title},
                             Field{"kind", &BuildingIssue::kind},
                             Field{"status", &BuildingIssue::status},
                             Field{"priority", &BuildingIssue::priority},
                             Field{"assignedTo", &BuildingIssue::assignedTo},
                             Field{"date", &BuildingIssue::date},
                             Field{"author", &BuildingIssue::author},
                             Field{"dueDate", &BuildingIssue::dueDate},
                             Field{"description", &BuildingIssue::description}};

std::string TextAt(const json& from, const char* name) {
    const auto found = from.find(name);
    return found != from.end() && found->is_string() ? found->get<std::string>() : std::string();
}

/// Null when there is no list
const json& ListAt(const json& from, const char* name) {
    static const json none = json::array();
    const auto found = from.find(name);
    return found != from.end() && found->is_array() ? *found : none;
}

std::optional<IssueView> ViewFrom(const json& from) {
    std::array<double, 11> all{};
    if (!from.is_array() || from.size() < 10 || from.size() > all.size()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < from.size(); ++i) {
        if (!from[i].is_number()) {
            return std::nullopt;
        }
        all[i] = from[i].get<double>();
    }
    IssueView view{{all[0], all[1], all[2]}, {all[3], all[4], all[5]}, {all[6], all[7], all[8]}, all[9]};
    if (from.size() == all.size()) {
        view.height = all[10];
    }
    return view;
}

json ToJson(const IssueView& view) {
    json out{view.eye.x, view.eye.y, view.eye.z, view.direction.x, view.direction.y, view.direction.z, view.up.x, view.up.y, view.up.z, view.angle};
    if (view.height) {
        out.push_back(*view.height);
    }
    return out;
}

BuildingIssue IssueFrom(const json& from) {
    BuildingIssue issue;
    for (const auto& field : kFields) {
        issue.*field.text = TextAt(from, field.name);
    }
    for (const auto& part : ListAt(from, "parts")) {
        if (part.is_string()) {
            issue.parts.push_back(part.get<std::string>());
        }
    }
    for (const auto& each : ListAt(from, "comments")) {
        if (each.is_object()) {
            issue.comments.push_back({TextAt(each, "id"), TextAt(each, "date"), TextAt(each, "author"), TextAt(each, "text")});
        }
    }
    if (const auto view = from.find("view"); view != from.end()) {
        issue.view = ViewFrom(*view);
    }
    issue.picture = ToBytes(TextAt(from, "picture"));
    return issue;
}

} // namespace

std::string NewIssueId() {
    std::random_device source;
    std::string id;
    for (int i = 0; i < 32; ++i) {
        // The form of random IDs: a 4 in the third group, and 8 to b at the start of the fourth
        const unsigned value = i == 12 ? 4U : i == 16 ? 8U + source() % 4U : source() % 16U;
        id += i == 8 || i == 12 || i == 16 || i == 20 ? "-" : "";
        id += "0123456789abcdef"[value];
    }
    return id;
}

std::string IssueDate() {
    return Now() + "Z";
}

std::string WriteIssues(const std::vector<BuildingIssue>& issues) {
    json all = json::array();
    for (const auto& issue : issues) {
        json one = json::object();
        for (const auto& field : kFields) {
            if (!(issue.*field.text).empty()) {
                one[field.name] = issue.*field.text;
            }
        }
        if (!issue.parts.empty()) {
            one["parts"] = issue.parts;
        }
        for (const auto& comment : issue.comments) {
            one["comments"].push_back({{"id", comment.id}, {"date", comment.date}, {"author", comment.author}, {"text", comment.text}});
        }
        if (issue.view) {
            one["view"] = ToJson(*issue.view);
        }
        if (!issue.picture.empty()) {
            one["picture"] = ToText(issue.picture);
        }
        all.push_back(std::move(one));
    }
    // Texts from other files can hold letters that are no UTF-8.
    return all.empty() ? std::string() : json{{"issues", std::move(all)}}.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::vector<BuildingIssue> ReadIssues(std::string_view text) {
    std::vector<BuildingIssue> issues;
    const auto read = json::parse(text, nullptr, false);
    if (!read.is_object()) {
        return issues;
    }
    for (const auto& each : ListAt(read, "issues")) {
        if (each.is_object() && !TextAt(each, "id").empty()) {
            issues.push_back(IssueFrom(each));
        }
    }
    return issues;
}

std::size_t MergeIssues(std::vector<BuildingIssue>& issues, std::vector<BuildingIssue> others) {
    std::size_t added = 0;
    for (auto& other : others) {
        const auto known = std::find_if(issues.begin(), issues.end(), [&](const auto& each) { return each.id == other.id; });
        if (known == issues.end()) {
            issues.push_back(std::move(other));
            ++added;
            continue;
        }
        for (const auto& comment : known->comments) {
            const auto isSame = [&](const auto& each) { return each.id == comment.id; };
            if (std::none_of(other.comments.begin(), other.comments.end(), isSame)) {
                other.comments.push_back(comment);
            }
        }
        std::stable_sort(other.comments.begin(), other.comments.end(), [](const auto& a, const auto& b) { return a.date < b.date; });
        other.picture = other.picture.empty() ? std::move(known->picture) : std::move(other.picture);
        other.view = other.view ? other.view : known->view;
        *known = std::move(other);
    }
    return added;
}

} // namespace spark3d::bim
