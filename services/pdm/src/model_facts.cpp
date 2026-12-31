// What the vault wants to know about a file of SPARK3D: which files it needs, and what stands in its title block.
#include "spark3d/services/pdm/workspace.hpp"

#include "part_counts.hpp"

#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/package/json_texts.hpp"
#include "spark3d/package/property_texts.hpp"

#include <QFile>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <string_view>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using json = nlohmann::json;
using package::Kind;

namespace {

constexpr std::string_view kLibraryPart = "library:"; // Standard parts, which have no file
constexpr char kSameFile = '#';                       // Before the place of another document in the same file

struct Document {
    Kind kind = Kind::Part;
    json content;
};
using Documents = std::map<std::string, Document>; // By their places in the file

std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

/// A text of the JSON object, or nothing.
std::string TextIn(const json& object, const char* name) {
    if (!object.is_object()) {
        return {};
    }
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

/// A setting that is JSON itself. Older files have it as a text.
json SettingIn(const json& properties, const char* name) {
    const auto found = properties.find(name);
    return found == properties.end() ? json() : found->is_string() ? json::parse(found->get_ref<const std::string&>(), nullptr, false) : *found;
}

std::string_view EntryOf(Kind kind) {
    return kind == Kind::Presentation ? package::kPresentationEntry : kind == Kind::Drawing ? package::kDrawingEntry : package::kDocumentEntry;
}

[[noreturn]] void SayDamaged(const fs::path& path) {
    throw VaultError(Utf8(path) + " is damaged. Save it again before you put it into the vault.");
}

json ReadOldDocument(const fs::path& path) {
    QFile file(QString::fromStdU16String(path.u16string()));
    if (!file.open(QIODevice::ReadOnly)) {
        throw VaultError(Utf8(path) + " cannot be read. " + file.errorString().toStdString());
    }
    std::string error;
    const auto text = package::DocumentText(file.readAll().toStdString(), error);
    return text ? json::parse(*text, nullptr, false) : json();
}

Documents ReadDocuments(const fs::path& path) {
    Documents out;
    const auto whole = package::Reader::OpenFile(path);
    if (!whole) {
        out[""].content = ReadOldDocument(path);
    } else {
        for (const auto& [inside, name, kind] : package::DocumentsIn(path)) {
            const auto text = whole->In(inside).Read(EntryOf(kind));
            if (!text || package::IsTooDeep(*text)) {
                SayDamaged(path);
            }
            out[inside] = {kind, json::parse(*text, nullptr, false)};
        }
    }
    if (!out.contains("") || std::any_of(out.begin(), out.end(), [](const auto& each) { return !each.second.content.is_object(); })) {
        SayDamaged(path);
    }
    return out;
}

/// The file of a link, which can also name one document inside of that file
std::string FileOf(const std::string& link) {
    const auto place = package::PlaceOf(fs::path(std::u8string(link.begin(), link.end())));
    return place.IsMain() ? link : Utf8(place.file); // As it was written, because a path can lose the "//" of another computer
}

/// The files that this document names, without those that are in the same file
void AddUses(const Document& document, std::set<std::string>& uses) {
    const auto add = [&uses](const std::string& file) {
        if (!file.empty() && !file.starts_with(kLibraryPart) && file.front() != kSameFile) {
            uses.insert(FileOf(file));
        }
    };
    const auto addEach = [&](const char* list, const char* name) {
        if (const auto found = document.content.find(list); found != document.content.end() && found->is_array()) {
            for (const auto& each : *found) {
                add(TextIn(each, name));
            }
        }
    };
    if (document.kind == Kind::Presentation) {
        add(TextIn(document.content, "model"));
    } else if (document.kind == Kind::Drawing) {
        addEach("models", "file");
    }
    addEach("features", "component");
    if (const auto properties = document.content.find("properties"); properties != document.content.end() && properties->is_object()) {
        add(TextIn(*properties, "parameterSheet"));
        add(TextIn(SettingIn(*properties, "render"), "photo"));
    }
}

bool IsAssembly(const json& document) {
    const auto features = document.find("features");
    const bool hasParts = features != document.end() && features->is_array() &&
                          std::any_of(features->begin(), features->end(), [](const json& feature) { return TextIn(feature, "type") == "Component"; });
    const auto properties = document.find("properties");
    return hasParts || (properties != document.end() && !TextIn(*properties, "assembly").empty()); // One that has no parts yet
}

/// The part number in the properties of the document. A formula is none, because only SPARK3D itself can calculate it.
std::string NumberIn(const json& content) {
    const auto records = content.find("records");
    std::string number = records == content.end() || !records->is_object() ? std::string() : TextIn(SettingIn(*records, "project"), "partNumber");
    return number.starts_with('=') ? std::string() : number;
}

Properties PropertiesOf(const Document& document) {
    Properties out;
    const auto add = [&out](const char* name, const std::string& value) {
        if (!value.empty()) {
            out[name] = value;
        }
    };
    if (document.kind != Kind::Presentation) {
        for (const auto& [name, text] : package::PropertyTextsIn(document.content, document.kind)) {
            if (!text.starts_with('=')) { // Only SPARK3D itself can calculate a formula.
                add(name == "Part Number" ? kNumberProperty : name.c_str(), text);
            }
        }
    }
    // After the user's own ones, which can have these names too
    out.erase("Contents");
    out.erase(kInnerNumbersProperty);
    out.erase("Material");
    if (const auto properties = document.content.find("properties"); properties != document.content.end() && properties->is_object()) {
        add("Material", TextIn(*properties, "material"));
    }
    out[kTypeProperty] = document.kind == Kind::Presentation   ? kPresentationType
                         : document.kind == Kind::Drawing      ? kDrawingType
                         : IsAssembly(document.content)        ? kAssemblyType
                                                               : kPartType;
    return out;
}

/// Adds up the parts of a document, and those of the assemblies in the same file that it places.
void AddCounts(const Documents& documents, const std::string& inside, int times, std::set<std::string>& above, std::map<std::string, int>& counts) {
    const auto document = documents.find(inside);
    if (document == documents.end() || !above.insert(inside).second) {
        return; // A damaged file can have an assembly inside itself.
    }
    for (const auto& [part, count] : CountParts(document->second.content)) {
        if (part.front() == kSameFile) {
            AddCounts(documents, part.substr(1), times * count, above, counts);
        } else {
            counts[part.starts_with(kLibraryPart) ? part : FileOf(part)] += times * count;
        }
    }
    above.erase(inside);
}

/// The parts and assemblies beside the main document, each with its revision
std::string ContentsOf(const Documents& documents) {
    std::string out;
    for (const auto& [inside, document] : documents) {
        if (inside.empty() || document.kind == Kind::Drawing || document.kind == Kind::Presentation) {
            continue;
        }
        const auto records = document.content.find("records");
        const std::string revision = records == document.content.end() ? std::string() : TextIn(SettingIn(*records, "project"), "revision");
        out += (out.empty() ? "" : ", ") + inside.substr(inside.find('/') + 1) + (revision.empty() ? "" : " (revision " + revision + ")");
    }
    return out;
}

/// The numbers of the parts that ContentsOf names
std::string InnerNumbersOf(const Documents& documents) {
    std::string out;
    for (const auto& [inside, document] : documents) {
        if (const std::string number = NumberIn(document.content); !inside.empty() && !number.empty()) {
            out += (out.empty() ? "" : ", ") + number;
        }
    }
    return out;
}

} // namespace

ModelFacts ReadFacts(const fs::path& path) {
    ModelFacts facts;
    if (package::IsInstructionAt(path)) {
        if (const auto link = package::InstructionLinkIn(path)) {
            facts.uses.push_back(link->path);
            facts.counts.emplace(link->path, 0);
        }
        return facts;
    }
    if (package::OwnFileAt(path) == package::OwnFile::None) {
        return facts;
    }
    const auto documents = ReadDocuments(path);
    facts.properties = PropertiesOf(documents.at(""));
    if (auto contents = ContentsOf(documents); !contents.empty()) {
        facts.properties["Contents"] = std::move(contents);
    }
    if (auto numbers = InnerNumbersOf(documents); !numbers.empty()) {
        facts.properties[kInnerNumbersProperty] = std::move(numbers);
    }
    std::set<std::string> uses;
    for (const auto& [inside, document] : documents) {
        AddUses(document, uses);
    }
    facts.uses.assign(uses.begin(), uses.end());
    std::map<std::string, int> counts;
    std::set<std::string> above;
    AddCounts(documents, "", 1, above, counts);
    for (const auto& [part, count] : counts) {
        if (part.starts_with(kLibraryPart)) {
            facts.standardParts.emplace(part, count);
        } else if (uses.contains(part)) {
            facts.counts.emplace(part, count);
        }
    }
    for (const auto& use : uses) {
        facts.counts.try_emplace(use, 0);
    }
    return facts;
}

} // namespace spark3d::services::pdm
