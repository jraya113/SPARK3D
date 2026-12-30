#include "spark3d/services/plugins/plugin.hpp"

#include "spark3d/package/package.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::services::plugins {

namespace {

using json = nlohmann::json;

constexpr std::size_t kLargestManifest = 256 * 1024;
constexpr std::size_t kLargestScript = 1024 * 1024;
constexpr std::size_t kLargestIcon = 256 * 1024;
constexpr std::size_t kMostCommands = 40;
constexpr std::size_t kMostFields = 40;
constexpr std::size_t kMostChoices = 100;
constexpr std::size_t kLongestName = 40;
constexpr std::size_t kLongestLabel = 80;
constexpr std::size_t kLongestText = 1000;
constexpr double kLargestNumber = 1.0e6;

constexpr std::array kKinds{
    std::pair{"length", FieldKind::Length}, std::pair{"angle", FieldKind::Angle}, std::pair{"number", FieldKind::Number},
    std::pair{"count", FieldKind::Count},   std::pair{"yes_no", FieldKind::YesNo}, std::pair{"choice", FieldKind::Choice},
    std::pair{"text", FieldKind::Text},     std::pair{"pick", FieldKind::Pick}};

/// What is wrong with a plugin
struct PluginError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

bool IsLetter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

const json& Member(const json& object, const char* key, const std::string& where) {
    const auto found = object.find(key);
    if (found == object.end()) {
        throw PluginError(where + " has no \"" + key + "\"");
    }
    return *found;
}

/// A text for one line on the screen. Empty when it is missing and `isNeeded` is false.
std::string Line(const json& object, const char* key, std::size_t longest, bool isNeeded, const std::string& where) {
    if (!isNeeded && !object.contains(key)) {
        return {};
    }
    const json& value = Member(object, key, where);
    if (!value.is_string()) {
        throw PluginError(where + ": \"" + key + "\" has to be a text");
    }
    auto text = value.get<std::string>();
    const bool isBlank = std::all_of(text.begin(), text.end(), [](char c) { return c == ' '; });
    const bool hasControls = std::any_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < ' ' || c == 127; });
    if ((isNeeded && isBlank) || hasControls || text.size() > longest) {
        throw PluginError(where + ": \"" + key + "\" has to be one line of at most " + std::to_string(longest) + " characters");
    }
    return text;
}

std::string Id(const json& object, const std::string& where) {
    auto id = Line(object, "id", kLongestName, true, where);
    if (!IsId(id)) {
        throw PluginError(where + ": \"id\" may only have small letters, digits, - and _");
    }
    return id;
}

bool Flag(const json& object, const char* key, const std::string& where) {
    const auto found = object.find(key);
    if (found == object.end()) {
        return false;
    }
    if (!found->is_boolean()) {
        throw PluginError(where + ": \"" + key + "\" has to be true or false");
    }
    return found->get<bool>();
}

double Number(const json& object, const char* key, double otherwise, const std::string& where) {
    const auto found = object.find(key);
    if (found == object.end()) {
        return otherwise;
    }
    const double value = found->is_number() ? found->get<double>() : kLargestNumber * 2.0;
    if (!(std::abs(value) <= kLargestNumber)) {
        throw PluginError(where + ": \"" + key + "\" has to be a number up to 1000000");
    }
    return value;
}

/// The name of a file that lies directly in the folder of the plugin.
std::string FileName(const json& object, const char* key, std::string_view ending, bool isNeeded, const std::string& where) {
    auto name = Line(object, key, kLongestName, isNeeded, where);
    const bool isPlain = std::all_of(name.begin(), name.end(), [](char c) { return IsLetter(c) || IsDigit(c) || c == '-' || c == '_' || c == '.'; });
    if (!name.empty() && (!isPlain || name.front() == '.' || !name.ends_with(ending) || name.size() == ending.size())) {
        throw PluginError(where + ": \"" + key + "\" has to be a file beside plugin.json, with letters and digits and the ending " + std::string(ending));
    }
    return name;
}

const json& List(const json& object, const char* key, std::size_t least, std::size_t most, const std::string& where) {
    const json& list = Member(object, key, where);
    if (!list.is_array() || list.size() < least || list.size() > most) {
        throw PluginError(where + ": \"" + key + "\" has to be a list of " + std::to_string(least) + " to " + std::to_string(most) + " entries");
    }
    return list;
}

void ReadNumbers(Field& field, const json& entry, const std::string& where) {
    const bool isLength = field.kind == FieldKind::Length;
    const bool isAngle = field.kind == FieldKind::Angle;
    const bool isCount = field.kind == FieldKind::Count;
    field.min = Number(entry, "min", isLength ? 0.001 : isAngle ? -360.0 : isCount ? 1.0 : -kLargestNumber, where);
    field.max = Number(entry, "max", isLength ? 10000.0 : isAngle ? 360.0 : isCount ? 1000.0 : kLargestNumber, where);
    field.value = Number(entry, "value", std::clamp(0.0, std::min(field.min, field.max), field.max), where);
    if (field.min > field.max || field.value < field.min || field.value > field.max) {
        throw PluginError(where + ": \"value\" has to lie between \"min\" and \"max\"");
    }
    if (isCount && (field.value != std::floor(field.value) || field.min != std::floor(field.min) || field.max != std::floor(field.max))) {
        throw PluginError(where + " counts, so its numbers have to be whole");
    }
}

void ReadChoices(Field& field, const json& entry, const std::string& where) {
    for (const auto& each : List(entry, "choices", 1, kMostChoices, where)) {
        field.choices.push_back(Line(json{{"choices", each}}, "choices", kLongestLabel, true, where));
    }
    if (entry.contains("value")) {
        const auto wanted = Line(entry, "value", kLongestLabel, true, where);
        const auto found = std::find(field.choices.begin(), field.choices.end(), wanted);
        if (found == field.choices.end()) {
            throw PluginError(where + ": \"value\" has to be one of the choices");
        }
        field.value = static_cast<double>(found - field.choices.begin());
    }
}

void ReadPicks(Field& field, const json& entry, const std::string& where) {
    for (const auto& each : List(entry, "of", 1, 3, where)) {
        bool* const picks = each == "face" ? &field.picksFaces : each == "edge" ? &field.picksEdges : each == "body" ? &field.picksBodies : nullptr;
        if (!picks) {
            throw PluginError(where + ": \"of\" takes \"face\", \"edge\" and \"body\"");
        }
        *picks = true;
    }
    field.many = Flag(entry, "many", where);
    field.optional = Flag(entry, "optional", where);
}

Field ReadField(const json& entry, const std::string& command) {
    if (!entry.is_object()) {
        throw PluginError(command + ": each field has to be an object");
    }
    Field field;
    field.name = Line(entry, "name", kLongestName, true, command);
    const auto isNamePart = [](char c) { return IsLetter(c) || IsDigit(c) || c == '_'; };
    if (!IsLetter(field.name.front()) || !std::all_of(field.name.begin(), field.name.end(), isNamePart)) {
        throw PluginError(command + ": the name of a field starts with a letter and has only letters, digits and _");
    }
    const std::string where = command + ", field " + field.name;
    field.label = Line(entry, "label", kLongestLabel, true, where);
    const auto kind = Line(entry, "kind", kLongestName, true, where);
    const auto known = std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& k) { return kind == k.first; });
    if (known == kKinds.end()) {
        throw PluginError(where + ": there is no kind \"" + kind + "\"");
    }
    field.kind = known->second;
    switch (field.kind) {
    case FieldKind::Length:
    case FieldKind::Angle:
    case FieldKind::Number:
    case FieldKind::Count: ReadNumbers(field, entry, where); break;
    case FieldKind::YesNo: field.value = Flag(entry, "value", where) ? 1.0 : 0.0; break;
    case FieldKind::Choice: ReadChoices(field, entry, where); break;
    case FieldKind::Text: field.text = Line(entry, "value", kLongestText, false, where); break;
    case FieldKind::Pick: ReadPicks(field, entry, where); break;
    }
    return field;
}

std::string Content(const FileSource& files, const std::string& name, std::size_t most) {
    auto content = files(name, most);
    if (!content) {
        throw PluginError(name + " is missing, too large or not a normal file");
    }
    return std::move(*content);
}

Command ReadCommand(const json& entry, const FileSource& files) {
    if (!entry.is_object()) {
        throw PluginError("Each command has to be an object");
    }
    Command command;
    command.id = Id(entry, "A command");
    const std::string where = "Command " + command.id;
    command.title = Line(entry, "title", kLongestLabel, true, where);
    command.tip = Line(entry, "tip", kLongestText, false, where);
    command.scriptFile = FileName(entry, "script", ".js", true, where);
    command.iconFile = FileName(entry, "icon", ".png", false, where);
    if (entry.contains("fields")) {
        std::set<std::string> names;
        for (const auto& each : List(entry, "fields", 0, kMostFields, where)) {
            command.fields.push_back(ReadField(each, where));
            if (!names.insert(command.fields.back().name).second) {
                throw PluginError(where + " has two fields called " + command.fields.back().name);
            }
        }
    }
    command.script = Content(files, command.scriptFile, kLargestScript);
    if (!command.iconFile.empty()) {
        command.icon = Content(files, command.iconFile, kLargestIcon);
        constexpr std::string_view kPng = "\x89PNG\r\n\x1a\n";
        if (!command.icon.starts_with(kPng)) {
            throw PluginError(command.iconFile + " is not a PNG picture");
        }
    }
    return command;
}

Plugin Read(const FileSource& files) {
    Plugin plugin;
    plugin.manifest = Content(files, "plugin.json", kLargestManifest);
    const auto root = package::IsTooDeep(plugin.manifest) ? json() : json::parse(plugin.manifest, nullptr, false);
    if (!root.is_object()) {
        throw PluginError("plugin.json is not valid JSON");
    }
    const std::string where = "plugin.json";
    const json& api = Member(root, "api", where);
    if (!api.is_number_integer() || api < 1) {
        throw PluginError(where + ": \"api\" has to be 1");
    }
    if (api > kApi) {
        throw PluginError("This plugin needs a newer version of SPARK3D");
    }
    plugin.id = Id(root, where);
    plugin.name = Line(root, "name", kLongestLabel, true, where);
    plugin.version = Line(root, "version", kLongestName, true, where);
    plugin.author = Line(root, "author", kLongestLabel, false, where);
    plugin.description = Line(root, "description", kLongestText, false, where);
    std::set<std::string> ids;
    for (const auto& each : List(root, "commands", 1, kMostCommands, where)) {
        plugin.commands.push_back(ReadCommand(each, files));
        if (!ids.insert(plugin.commands.back().id).second) {
            throw PluginError("There are two commands called " + plugin.commands.back().id);
        }
    }
    return plugin;
}

} // namespace

bool IsId(std::string_view text) {
    return !text.empty() && text.size() <= kLongestName &&
           std::all_of(text.begin(), text.end(), [](char c) { return (c >= 'a' && c <= 'z') || IsDigit(c) || c == '-' || c == '_'; });
}

kernel::Result<Plugin> ReadPlugin(const FileSource& files) {
    try {
        return kernel::Result<Plugin>::Success(Read(files));
    } catch (const PluginError& problem) {
        return kernel::Result<Plugin>::Failure(problem.what());
    } catch (const json::exception& problem) { // Such as a text that is not UTF-8
        return kernel::Result<Plugin>::Failure(std::string("plugin.json cannot be read: ") + problem.what());
    }
}

} // namespace spark3d::services::plugins
