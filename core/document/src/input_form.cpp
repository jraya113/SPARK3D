#include "spark3d/document/input_form.hpp"

#include "parameter_sheet_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

using nlohmann::json;

namespace {

using Kind = FormItem::Kind;

// These names are in saved files. Add new ones, but never change one.
constexpr std::array<std::pair<Kind, const char*>, 7> kKinds{{{Kind::Text, "text"},
                                                              {Kind::Value, "value"},
                                                              {Kind::Slider, "slider"},
                                                              {Kind::Switch, "switch"},
                                                              {Kind::Property, "property"},
                                                              {Kind::Button, "button"},
                                                              {Kind::Include, "include"}}};

Kind KindNamed(const std::string& name) {
    const auto it = std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& each) { return name == each.second; });
    if (it == kKinds.end()) {
        throw std::invalid_argument("Unknown kind of field");
    }
    return it->first;
}

} // namespace

std::vector<InputForm> ParseForms(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    try {
        std::vector<InputForm> forms;
        const json all = json::parse(text);
        for (const auto& j : all) {
            InputForm form{j.at("name").get<std::string>(), {}, j.value("opens", false)};
            for (const auto& each : j.at("items")) {
                FormItem item;
                item.kind = KindNamed(each.at("kind").get<std::string>());
                item.target = each.value("target", std::string());
                item.label = each.value("label", std::string());
                item.low = each.value("low", item.low);
                item.high = each.value("high", item.high);
                item.step = each.value("step", item.step);
                for (const auto& setting : each.value("set", json::array())) {
                    item.set.push_back({setting.at("name").get<std::string>(), setting.at("formula").get<std::string>()});
                }
                form.items.push_back(std::move(item));
            }
            forms.push_back(std::move(form));
        }
        return forms;
    } catch (const std::exception&) {
        return {};
    }
}

std::string FormsText(const std::vector<InputForm>& forms) {
    if (forms.empty()) {
        return {};
    }
    json all = json::array();
    for (const auto& form : forms) {
        json items = json::array();
        for (const auto& item : form.items) {
            const auto kind = std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& each) { return each.first == item.kind; });
            json j{{"kind", kind->second}, {"target", item.target}, {"label", item.label}};
            if (item.kind == Kind::Slider) {
                j["low"] = item.low;
                j["high"] = item.high;
                j["step"] = item.step;
            }
            for (const auto& setting : item.set) {
                j["set"].push_back({{"name", setting.name}, {"formula", setting.expression}});
            }
            items.push_back(std::move(j));
        }
        json j{{"name", form.name}, {"items", std::move(items)}};
        if (form.opensWithDocument) {
            j["opens"] = true;
        }
        all.push_back(std::move(j));
    }
    return all.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::vector<InputForm> ReadForms(const ICommandSession& session) {
    return ParseForms(session.Record(kFormsRecord));
}

CommandResult StoreForms(ICommandSession& session, const std::vector<InputForm>& forms) {
    std::set<std::string> names;
    for (const auto& form : forms) {
        if (form.name.empty()) {
            return CommandResult::Failure("Forms", "A form needs a name");
        }
        if (!names.insert(ToLower(form.name)).second) {
            return CommandResult::Failure("Forms", "There are two forms with the name " + form.name);
        }
    }
    return session.SetRecord(kFormsRecord, FormsText(forms));
}

std::optional<std::vector<ParameterInput>> ParseSettings(std::string_view text) {
    std::vector<ParameterInput> out;
    while (!text.empty()) {
        const auto end = std::min(text.find(';'), text.size());
        const auto part = Trimmed(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        if (part.empty()) {
            continue;
        }
        const auto equals = part.find('=');
        if (equals == std::string_view::npos) {
            return std::nullopt;
        }
        const auto name = Trimmed(part.substr(0, equals));
        const auto formula = Trimmed(part.substr(equals + 1));
        if (name.empty() || formula.empty()) {
            return std::nullopt;
        }
        out.push_back({std::string(name), std::string(formula)});
    }
    return out;
}

std::string SettingsText(const std::vector<ParameterInput>& settings) {
    std::string out;
    for (const auto& each : settings) {
        out += (out.empty() ? "" : "; ") + each.name + " = " + each.expression;
    }
    return out;
}

} // namespace spark3d::document
