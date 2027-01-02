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
constexpr std::array kPlaces{std::pair{"part", Place::Part}, std::pair{"assembly", Place::Assembly}, std::pair{"anywhere", Place::Anywhere}};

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

/// Windows opens a device instead of a file called CON, nul.txt or COM1.
bool IsDeviceName(std::string_view part) {
    std::string stem(part.substr(0, part.find('.')));
    std::transform(stem.begin(), stem.end(), stem.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    return stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
           (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && IsDigit(stem.back()));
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
        throw PluginError(where + ": \"" + key + "\" has to be a file beside addon.json, with letters and digits and the ending " + std::string(ending));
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

std::vector<Field> Fields(const json& entry, const std::string& where) {
    std::vector<Field> fields;
    std::set<std::string> names;
    for (const auto& each : List(entry, "fields", 0, kMostFields, where)) {
        fields.push_back(ReadField(each, where));
        if (!names.insert(fields.back().name).second) {
            throw PluginError(where + " has two fields called " + fields.back().name);
        }
    }
    return fields;
}

std::string Content(const FileSource& files, const std::string& name, std::size_t most) {
    auto content = files(name, most);
    if (!content) {
        throw PluginError(name + " is missing, too large or not a normal file");
    }
    return std::move(*content);
}

Place ReadPlace(const json& entry, const std::string& where) {
    if (!entry.contains("where")) {
        return Place::Part;
    }
    const auto name = Line(entry, "where", kLongestName, true, where);
    const auto known = std::find_if(kPlaces.begin(), kPlaces.end(), [&](const auto& p) { return name == p.first; });
    if (known == kPlaces.end()) {
        throw PluginError(where + ": \"where\" takes \"part\", \"assembly\" and \"anywhere\"");
    }
    return known->second;
}

/// The program for one system, or nothing.
std::string ProgramName(const json& all, const char* system, std::string_view ending) {
    auto name = Line(all, system, kLongestText, false, "\"program\"");
    if (!name.empty() && (!IsInnerFile(name) || !name.ends_with(ending) || name.size() == ending.size())) {
        throw PluginError(std::string("\"program\": \"") + system + "\" has to be a file in the folder of the add-on" +
                          (ending.empty() ? "" : " with the ending " + std::string(ending)));
    }
    return name;
}

/// The name of a program that is installed on the computer. It is no path, so that it works on every computer.
std::string RunsWith(const json& root, const std::string& where) {
    auto name = Line(root, "runs_with", kLongestName, false, where);
    if (!std::all_of(name.begin(), name.end(), [](char c) { return IsLetter(c) || IsDigit(c) || c == '-' || c == '_' || c == '.' || c == '+'; }) ||
        name.starts_with('.')) {
        throw PluginError(where + ": \"runs_with\" has to be the name of a program, such as python");
    }
    return name;
}

void ReadProgram(Plugin& plugin, const json& root, const std::string& where) {
    const auto found = root.find("program");
    if (found == root.end()) {
        return;
    }
    plugin.runsWith = RunsWith(root, where);
    const json both = found->is_string() ? json{{"windows", *found}, {"linux", *found}} : *found;
    if (!both.is_object()) {
        throw PluginError(where + ": \"program\" has to be the name of a file, or an object with one for \"windows\" and \"linux\"");
    }
    plugin.windowsProgram = ProgramName(both, "windows", plugin.runsWith.empty() ? ".exe" : "");
    plugin.linuxProgram = ProgramName(both, "linux", "");
    if (!plugin.HasProgram()) {
        throw PluginError(where + ": \"program\" has to name a file for \"windows\" or \"linux\"");
    }
    if (root["api"] < 2) {
        throw PluginError(where + ": an add-on with a \"program\" needs \"api\" 2");
    }
}

/// Takes the script of a command, or what stands in its place.
void ReadWork(Command& command, const json& entry, const FileSource& files, const Plugin& plugin, const std::string& where) {
    const bool hasBuilder = entry.contains("builder");
    if (hasBuilder && !plugin.isBuiltIn) {
        throw PluginError(where + ": only add-ons that come with Spark Designer can have a \"builder\"");
    }
    if (plugin.HasProgram() || hasBuilder) {
        command.place = ReadPlace(entry, where);
        if (entry.contains("script")) {
            throw PluginError(where + ": an add-on has either a \"program\" or scripts");
        }
        command.builder = Line(entry, "builder", kLongestName, hasBuilder, where);
        return;
    }
    if (entry.contains("where")) {
        throw PluginError(where + ": scripts work on parts, so \"where\" is only for add-ons with a \"program\"");
    }
    command.scriptFile = FileName(entry, "script", ".js", true, where);
    command.script = Content(files, command.scriptFile, kLargestScript);
}

Command ReadCommand(const json& entry, const FileSource& files, const Plugin& plugin) {
    if (!entry.is_object()) {
        throw PluginError("Each command has to be an object");
    }
    Command command;
    command.id = Id(entry, "A command");
    const std::string where = "Command " + command.id;
    command.title = Line(entry, "title", kLongestLabel, true, where);
    command.tip = Line(entry, "tip", kLongestText, false, where);
    command.group = Line(entry, "group", kLongestLabel, false, where);
    if (plugin.isBuiltIn) {
        command.iconName = Line(entry, "icon_name", kLongestName, false, where);
    }
    command.iconFile = FileName(entry, "icon", ".png", false, where);
    if (entry.contains("fields")) {
        command.fields = Fields(entry, where);
    }
    ReadWork(command, entry, files, plugin, where);
    if (!command.iconFile.empty()) {
        command.icon = Content(files, command.iconFile, kLargestIcon);
        constexpr std::string_view kPng = "\x89PNG\r\n\x1a\n";
        if (!command.icon.starts_with(kPng)) {
            throw PluginError(command.iconFile + " is not a PNG picture");
        }
    }
    return command;
}

Plugin Read(const FileSource& files, bool isBuiltIn) {
    Plugin plugin;
    plugin.isBuiltIn = isBuiltIn;
    plugin.manifest = Content(files, kManifestFile, kLargestManifest);
    const auto root = package::IsTooDeep(plugin.manifest) ? json() : json::parse(plugin.manifest, nullptr, false);
    if (!root.is_object()) {
        throw PluginError("addon.json is not valid JSON");
    }
    const std::string where = "addon.json";
    const json& api = Member(root, "api", where);
    if (!api.is_number_integer() || api < 1) {
        throw PluginError(where + ": \"api\" has to be 1 or 2");
    }
    if (api > kApi) {
        throw PluginError("This add-on needs a newer version of Spark Designer");
    }
    plugin.id = Id(root, where);
    plugin.name = Line(root, "name", kLongestLabel, true, where);
    plugin.version = Line(root, "version", kLongestName, true, where);
    plugin.author = Line(root, "author", kLongestLabel, false, where);
    plugin.description = Line(root, "description", kLongestText, false, where);
    ReadProgram(plugin, root, where);
    std::set<std::string> ids;
    for (const auto& each : List(root, "commands", 1, kMostCommands, where)) {
        plugin.commands.push_back(ReadCommand(each, files, plugin));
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

kernel::Result<std::vector<Field>> ReadFields(const std::string& list) {
    using Out = kernel::Result<std::vector<Field>>;
    if (list.size() > kLargestManifest || package::IsTooDeep(list)) {
        return Out::Failure("The fields are too large");
    }
    try {
        return Out::Success(Fields(json{{"fields", json::parse(list)}}, "The question"));
    } catch (const std::exception& problem) { // Of the fields or of the JSON
        return Out::Failure(problem.what());
    }
}

bool IsInnerFile(std::string_view name) {
    constexpr std::size_t kLongestPath = 200;
    constexpr std::string_view kForbidden = "\\:*?\"<>|"; // On Windows
    if (name.empty() || name.size() > kLongestPath) {
        return false;
    }
    for (std::size_t start = 0; start <= name.size();) {
        const std::size_t end = std::min(name.find('/', start), name.size());
        const std::string_view part = name.substr(start, end - start);
        // Windows drops dots and spaces at the end, and "." and ".." lead elsewhere.
        if (part.empty() || part.back() == '.' || part.back() == ' ' || IsDeviceName(part) ||
            std::any_of(part.begin(), part.end(), [&](char c) { return static_cast<unsigned char>(c) < ' ' || c == 127 || kForbidden.find(c) != kForbidden.npos; })) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

const std::string& Plugin::Program() const {
#if defined(_WIN32)
    return windowsProgram;
#elif defined(__linux__) && !defined(__ANDROID__)
    return linuxProgram;
#else
    static const std::string none;
    return none;
#endif
}

kernel::Result<Plugin> ReadPlugin(const FileSource& files, bool isBuiltIn) {
    try {
        return kernel::Result<Plugin>::Success(Read(files, isBuiltIn));
    } catch (const PluginError& problem) {
        return kernel::Result<Plugin>::Failure(problem.what());
    } catch (const json::exception& problem) { // Such as a text that is not UTF-8
        return kernel::Result<Plugin>::Failure(std::string("addon.json cannot be read: ") + problem.what());
    }
}

} // namespace spark3d::services::plugins
