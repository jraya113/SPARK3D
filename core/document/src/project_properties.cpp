#include "spark3d/document/project_properties.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/parameter_notes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>

namespace spark3d::document {

using nlohmann::json;

namespace {

// These names are in saved files, in the order of kPropertyFields. Add new ones, but never change one.
constexpr std::array<const char*, kPropertyFields.size()> kKeys{
    "partNumber", "revision", "title", "description", "comments", "stockNumber", "vendor", "cost", "designer",
    "engineer", "checkedBy", "approvedBy", "status", "project", "company", "keywords", "created", "link"};

/// Without the noise of the last digits, and with a point.
std::string ShortNumber(double value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.4f", value);
    std::string out = text;
    std::replace(out.begin(), out.end(), ',', '.');
    out.erase(out.find_last_not_of('0') + 1);
    if (out.back() == '.') {
        out.pop_back();
    }
    return out == "-0" ? "0" : out;
}

/// Puts the texts of others into one that asks for them.
class Writer {
public:
    Writer(const ProjectProperties& properties, const std::map<std::string, double>& parameters) {
        for (const auto& [name, value] : parameters) {
            texts_[ToLower(name)] = ShortNumber(value);
        }
        for (const auto& own : properties.own) {
            texts_[ToLower(own.name)] = own.value;
        }
        for (const auto& field : kPropertyFields) {
            texts_[ToLower(field.name)] = properties.*field.text;
        }
    }

    /// The text of the property `name`, or `typed` when it names none.
    std::string Write(const std::string& name, const std::string& typed) {
        if (typed.empty() || typed.front() != '=') {
            return typed;
        }
        const std::string key = ToLower(name);
        if (!open_.insert(key).second) {
            return {}; // It names itself.
        }
        std::string out;
        std::size_t done = 1;
        for (std::size_t from = typed.find('<', done); from != std::string::npos; from = typed.find('<', from + 1)) {
            const std::size_t end = typed.find('>', from);
            if (end == std::string::npos) {
                break;
            }
            const std::string wanted = typed.substr(from + 1, end - from - 1);
            const auto it = texts_.find(ToLower(wanted));
            if (it == texts_.end()) {
                continue;
            }
            out += typed.substr(done, from - done) + Write(wanted, it->second);
            done = end + 1;
            from = end;
        }
        open_.erase(key);
        return out + typed.substr(done);
    }

private:
    std::map<std::string, std::string> texts_; // As typed, by the name in lower case
    std::set<std::string> open_;               // What is being put together now
};

std::vector<std::string> ExportedIn(const std::map<std::string, std::string>& records) {
    const auto record = records.find(std::string(kParameterNotesRecord));
    return record == records.end() ? std::vector<std::string>{} : ExportedNames(ParseParameterNotes(record->second));
}

} // namespace

ProjectProperties ParseProjectProperties(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    try {
        const json j = json::parse(text);
        ProjectProperties out;
        for (std::size_t i = 0; i < kPropertyFields.size(); ++i) {
            out.*kPropertyFields[i].text = j.value(kKeys[i], std::string());
        }
        for (const auto& each : j.value("own", json::array())) {
            out.own.push_back({each.at("name").get<std::string>(), each.at("value").get<std::string>()});
        }
        return out;
    } catch (const json::exception&) {
        return {};
    }
}

std::string ProjectPropertiesText(const ProjectProperties& properties) {
    if (properties == ProjectProperties{}) {
        return {};
    }
    json j = json::object();
    for (std::size_t i = 0; i < kPropertyFields.size(); ++i) {
        if (const auto& text = properties.*kPropertyFields[i].text; !text.empty()) {
            j[kKeys[i]] = text;
        }
    }
    for (const auto& own : properties.own) {
        j["own"].push_back({{"name", own.name}, {"value", own.value}});
    }
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

CommandResult StoreProjectProperties(ICommandSession& session, const ProjectProperties& properties) {
    if (auto error = CheckProperties(properties); !error.empty()) {
        return CommandResult::Failure("Properties", std::move(error));
    }
    return session.SetRecord(kProjectRecord, ProjectPropertiesText(properties));
}

std::string CheckProperties(const ProjectProperties& properties) {
    std::set<std::string> names;
    for (const auto& field : kPropertyFields) {
        names.insert(ToLower(field.name));
    }
    for (const auto& own : properties.own) {
        if (own.name.empty()) {
            return "A property needs a name";
        }
        if (own.name.find_first_of("<>") != std::string::npos) {
            return "The name of a property cannot have < or > in it: " + own.name;
        }
        if (!names.insert(ToLower(own.name)).second) {
            return "There is already a property with the name " + own.name;
        }
    }
    return {};
}

PropertyTexts Resolved(const ProjectProperties& properties, const std::map<std::string, double>& parameters,
                       const std::vector<std::string>& exported) {
    Writer writer(properties, parameters);
    PropertyTexts out;
    const auto add = [&](const std::string& name, const std::string& typed) {
        if (auto text = writer.Write(name, typed); !text.empty() && TextOf(out, name).empty()) {
            out.emplace_back(name, std::move(text));
        }
    };
    for (const auto& field : kPropertyFields) {
        add(field.name, properties.*field.text);
    }
    for (const auto& own : properties.own) {
        add(own.name, own.value);
    }
    for (const auto& name : exported) {
        if (const auto it = parameters.find(name); it != parameters.end()) {
            add(name, ShortNumber(it->second));
        }
    }
    return out;
}

ProjectProperties OfVersion(ProjectProperties properties, const ConfigurationTable& table) {
    const auto* row = table.Find(table.active);
    if (!row) {
        return properties;
    }
    for (const auto& [name, text] : row->properties) {
        if (IsLookColumn(name) || text.empty()) {
            continue; // An empty cell takes what the document has.
        }
        const auto isCalled = [wanted = ToLower(name)](const auto& each) { return ToLower(each.name) == wanted; };
        const auto field = std::find_if(kPropertyFields.begin(), kPropertyFields.end(), isCalled);
        const auto own = std::find_if(properties.own.begin(), properties.own.end(), isCalled);
        if (field != kPropertyFields.end()) {
            properties.*field->text = text;
        } else if (own != properties.own.end()) {
            own->value = text;
        } else {
            properties.own.push_back({name, text});
        }
    }
    return properties;
}

PropertyTexts PropertiesOf(const ICommandSession& session) {
    std::map<std::string, double> values;
    for (const auto& p : session.ListGlobalParameters()) {
        if (p.valid) {
            values[p.name] = p.value;
        }
    }
    return Resolved(OfVersion(ParseProjectProperties(session.Record(kProjectRecord)), session.Configurations()), values,
                    ExportedNames(ParseParameterNotes(session.Record(kParameterNotesRecord))));
}

PropertyTexts PropertiesOf(const ComponentPart& part) {
    const auto record = part.records.find(std::string(kProjectRecord));
    return Resolved(record == part.records.end() ? ProjectProperties{} : ParseProjectProperties(record->second), part.parameters,
                    ExportedIn(part.records));
}

std::string TextOf(const PropertyTexts& properties, std::string_view name) {
    const std::string wanted = ToLower(std::string(name));
    const auto it = std::find_if(properties.begin(), properties.end(), [&](const auto& each) { return ToLower(each.first) == wanted; });
    return it == properties.end() ? std::string() : it->second;
}

} // namespace spark3d::document
