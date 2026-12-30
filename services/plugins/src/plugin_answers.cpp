#include "spark3d/services/plugins/plugin_answers.hpp"

#include "spark3d/package/package.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

namespace spark3d::services::plugins {

namespace {

using json = nlohmann::json;

constexpr std::size_t kLongestText = 1000;
constexpr std::size_t kMostItems = 1000;

const char* NameOf(FieldKind kind) {
    switch (kind) {
    case FieldKind::Length: return "length";
    case FieldKind::Angle: return "angle";
    case FieldKind::Number: return "number";
    case FieldKind::Count: return "count";
    case FieldKind::YesNo: return "yes_no";
    case FieldKind::Choice: return "choice";
    case FieldKind::Text: return "text";
    case FieldKind::Pick: return "pick";
    }
    return "";
}

bool IsNumber(FieldKind kind) {
    return kind == FieldKind::Length || kind == FieldKind::Angle || kind == FieldKind::Number || kind == FieldKind::Count;
}

/// What the field has at first. Nothing for a pick, which somebody has to make.
std::optional<json> Usual(const Field& field) {
    switch (field.kind) {
    case FieldKind::YesNo: return field.value != 0.0;
    case FieldKind::Choice: return field.choices.at(static_cast<std::size_t>(field.value));
    case FieldKind::Text: return field.text;
    case FieldKind::Pick: return field.optional ? std::optional<json>(field.many ? json::array() : json()) : std::nullopt;
    default: return field.value;
    }
}

bool IsItem(const Field& field, const json& item) {
    if (!item.is_object() || item.size() != 1 || !item.begin().value().is_string()) {
        return false;
    }
    const std::string kind = item.begin().key();
    return (kind == "face" && field.picksFaces) || (kind == "edge" && field.picksEdges) || (kind == "body" && field.picksBodies);
}

/// Why the field does not take this answer, or an empty text.
std::string Problem(const Field& field, const json& answer) {
    switch (field.kind) {
    case FieldKind::YesNo: return answer.is_boolean() ? "" : "has to be true or false";
    case FieldKind::Choice:
        return answer.is_string() && std::find(field.choices.begin(), field.choices.end(), answer.get<std::string>()) != field.choices.end()
                   ? ""
                   : "has to be one of its choices";
    case FieldKind::Text: return answer.is_string() && answer.get_ref<const std::string&>().size() <= kLongestText ? "" : "has to be a short text";
    case FieldKind::Pick: {
        const bool fits = field.many ? answer.is_array() && answer.size() <= kMostItems && (field.optional || !answer.empty()) &&
                                           std::all_of(answer.begin(), answer.end(), [&](const auto& item) { return IsItem(field, item); })
                                     : IsItem(field, answer) || (field.optional && answer.is_null());
        return fits ? "" : field.many ? "has to be a list of items such as {\"face\": ID}" : "has to be an item such as {\"face\": ID}";
    }
    default: break;
    }
    const double value = answer.is_number() ? answer.get<double>() : NAN;
    if (!(value >= field.min && value <= field.max)) {
        return "has to be a number from " + json(field.min).dump() + " to " + json(field.max).dump();
    }
    return field.kind == FieldKind::Count && value != std::floor(value) ? "has to be a whole number" : "";
}

} // namespace

std::string DescribeFields(const Command& command) {
    json out = json::array();
    for (const auto& field : command.fields) {
        json entry{{"name", field.name}, {"label", field.label}, {"kind", NameOf(field.kind)}};
        if (const auto usual = Usual(field)) {
            entry["value"] = *usual;
        }
        if (IsNumber(field.kind)) {
            entry["min"] = field.min;
            entry["max"] = field.max;
        } else if (field.kind == FieldKind::Choice) {
            entry["choices"] = field.choices;
        } else if (field.kind == FieldKind::Pick) {
            entry["of"] = json::array();
            for (const auto& [picks, name] : {std::pair{field.picksFaces, "face"}, {field.picksEdges, "edge"}, {field.picksBodies, "body"}}) {
                if (picks) {
                    entry["of"].push_back(name);
                }
            }
            entry["many"] = field.many;
        }
        out.push_back(std::move(entry));
    }
    return out.dump();
}

kernel::Result<std::string> CompleteAnswers(const Command& command, const std::string& given) {
    using Out = kernel::Result<std::string>;
    const json answers = package::IsTooDeep(given) ? json() : json::parse(given, nullptr, false);
    if (!answers.is_object()) {
        return Out::Failure("The answers have to be a JSON object");
    }
    for (const auto& [name, answer] : answers.items()) {
        if (std::none_of(command.fields.begin(), command.fields.end(), [&, &wanted = name](const auto& field) { return field.name == wanted; })) {
            return Out::Failure("There is no field \"" + name + "\"");
        }
    }
    json out = json::object();
    for (const auto& field : command.fields) {
        const auto found = answers.find(field.name);
        const auto answer = found != answers.end() ? std::optional<json>(*found) : Usual(field);
        if (!answer) {
            return Out::Failure("\"" + field.name + "\" needs an answer");
        }
        if (const auto problem = Problem(field, *answer); !problem.empty()) {
            return Out::Failure("\"" + field.name + "\" " + problem);
        }
        out[field.name] = *answer;
    }
    return Out::Success(out.dump());
}

} // namespace spark3d::services::plugins
