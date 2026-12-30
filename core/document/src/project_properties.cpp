#include "spark3d/document/project_properties.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/parameter_notes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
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

std::string InInches(double mm) {
    return ShortNumber(mm / MillimetersIn(LengthUnit::Inch));
}

/// Whether `text` goes on with this unit, as the text behind "<Width>" in "<Width> mm" does.
bool StartsWithUnit(std::string_view text, std::string_view unit) {
    text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
    return text.starts_with(unit) && (text.size() == unit.size() || std::isalnum(static_cast<unsigned char>(text[unit.size()])) == 0);
}

/// Puts the texts of others into one that asks for them.
class Writer {
public:
    Writer(const ProjectProperties& properties, const std::map<std::string, double>& parameters, const std::set<std::string>& inInches) {
        for (const auto& [name, value] : parameters) {
            texts_[ToLower(name)] = ShortNumber(value);
            if (inInches.contains(name)) {
                lengths_[ToLower(name)] = value;
            }
        }
        for (const auto& own : properties.own) {
            texts_[ToLower(own.name)] = own.value;
            lengths_.erase(ToLower(own.name));
        }
        for (const auto& field : kPropertyFields) {
            texts_[ToLower(field.name)] = properties.*field.text;
            lengths_.erase(ToLower(field.name));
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
            out += typed.substr(done, from - done);
            const auto length = lengths_.find(it->first);
            const std::string_view after = std::string_view(typed).substr(end + 1);
            if (length == lengths_.end() || StartsWithUnit(after, "mm")) {
                out += Write(wanted, it->second);
            } else {
                out += InInches(length->second) + (StartsWithUnit(after, "in") || after.starts_with('"') ? "" : " in");
            }
            done = end + 1;
            from = end;
        }
        open_.erase(key);
        return out + typed.substr(done);
    }

private:
    std::map<std::string, std::string> texts_; // As typed, by the name in lower case
    std::map<std::string, double> lengths_;    // In mm, of parameters that are written in inches
    std::set<std::string> open_;               // What is being put together now
};

/// The parameters that their notes call lengths, when the document is in inches.
std::set<std::string> LengthsInInches(LengthUnit unit, const ParameterNotes& notes) {
    std::set<std::string> out;
    for (const auto& [name, note] : notes) {
        if (unit == LengthUnit::Inch && note.kind == ValueKind::Length) {
            out.insert(name);
        }
    }
    return out;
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
                       const std::vector<std::string>& exported, const std::set<std::string>& inInches) {
    Writer writer(properties, parameters, inInches);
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
            add(name, inInches.contains(name) ? InInches(it->second) + " in" : ShortNumber(it->second));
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
    const auto notes = ParseParameterNotes(session.Record(kParameterNotesRecord));
    return Resolved(OfVersion(ParseProjectProperties(session.Record(kProjectRecord)), session.Configurations()), values, ExportedNames(notes),
                    LengthsInInches(UnitOf(session), notes));
}

PropertyTexts PropertiesOf(const ComponentPart& part) {
    const auto textOf = [&](std::string_view name) {
        const auto record = part.records.find(std::string(name));
        return record == part.records.end() ? std::string() : record->second;
    };
    const auto notes = ParseParameterNotes(textOf(kParameterNotesRecord));
    return Resolved(ParseProjectProperties(textOf(kProjectRecord)), part.parameters, ExportedNames(notes),
                    LengthsInInches(UnitOf(part.records), notes));
}

std::string TextOf(const PropertyTexts& properties, std::string_view name) {
    const std::string wanted = ToLower(std::string(name));
    const auto it = std::find_if(properties.begin(), properties.end(), [&](const auto& each) { return ToLower(each.first) == wanted; });
    return it == properties.end() ? std::string() : it->second;
}

} // namespace spark3d::document
