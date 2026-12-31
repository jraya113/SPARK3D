#include "spark3d/package/file_links.hpp"

#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/package/json_texts.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace spark3d::package {

namespace {

using nlohmann::json;
namespace fs = std::filesystem;

constexpr std::string_view kLibraryPart = "library:"; // Standard parts, which have no file
constexpr char kSameFile = '#';                       // Before the place of another document in the same file
constexpr const char* kNoMemory = "There is not enough memory to pack the file";

std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

fs::path FromUtf8(const std::string& text) {
    return {std::u8string(text.begin(), text.end())};
}

std::string StemOf(const std::string& link) {
    return Utf8(FromUtf8(link).stem());
}

std::string_view MainEntry(Kind kind) {
    return kind == Kind::Drawing ? kDrawingEntry : kind == Kind::Presentation ? kPresentationEntry : kDocumentEntry;
}

/// The file of a link, as it was written, and the place in it
struct Link {
    std::string file;
    std::string inside;
};
std::optional<Link> LinkIn(const json& object, const char* field) {
    const auto found = object.is_object() ? object.find(field) : object.end();
    if (found == object.end() || !found->is_string()) {
        return std::nullopt;
    }
    const auto& text = found->get_ref<const std::string&>();
    if (text.empty() || text.starts_with(kLibraryPart) || text.front() == kSameFile) {
        return std::nullopt;
    }
    const auto place = PlaceOf(FromUtf8(text));
    return place.IsMain() ? Link{text, {}} : Link{Utf8(place.file), place.inside};
}

/// Gives `each` every object of the document that can name a file, with the field for it.
template <class Each>
void ForLinks(Kind kind, json& document, const Each& each) {
    const auto inList = [&](const char* list, const char* field) {
        if (const auto found = document.find(list); found != document.end() && found->is_array()) {
            for (auto& object : *found) {
                each(object, field);
            }
        }
    };
    if (kind == Kind::Presentation) {
        each(document, "model");
    } else if (kind == Kind::Drawing) {
        inList("models", "file");
    }
    inList("features", "component");
    const auto properties = document.find("properties");
    if (properties == document.end() || !properties->is_object()) {
        return;
    }
    each(*properties, "parameterSheet");
    const auto render = properties->find("render");
    if (render == properties->end()) {
        return;
    }
    if (!render->is_string()) {
        each(*render, "photo");
        return;
    }
    json unfolded = json::parse(render->get_ref<const std::string&>(), nullptr, false); // Older files have it as a text.
    if (!unfolded.is_object()) {
        return;
    }
    const json before = unfolded;
    each(unfolded, "photo");
    if (unfolded != before) {
        *render = unfolded.dump();
    }
}

bool ChangeIn(Kind kind, json& document, const NewLink& change) {
    bool isChanged = false;
    ForLinks(kind, document, [&](json& object, const char* field) {
        const auto link = LinkIn(object, field);
        const std::string name = link ? change(link->file) : std::string();
        if (!link || name == link->file) {
            return;
        }
        object[field] = link->inside.empty() ? name : Utf8(AddressOf({FromUtf8(name), link->inside}));
        isChanged = true;
        const auto placed = object.find("name");
        const std::string before = StemOf(link->file) + ":";
        if (link->inside.empty() && placed != object.end() && placed->is_string() && placed->get_ref<const std::string&>().starts_with(before)) {
            *placed = StemOf(name) + ":" + placed->get<std::string>().substr(before.size());
        }
    });
    return isChanged;
}

/// Also a file from before there were packages, which then becomes one.
std::optional<Container> LoadAny(const fs::path& file, std::string& problem) {
    if (auto container = Container::Load(file, problem)) {
        return container;
    }
    std::ifstream stream(file, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(stream), {}};
    std::string ignored;
    const auto text = bytes.empty() || IsPackage(bytes) ? std::nullopt : DocumentText(bytes, ignored);
    const json content = text ? json::parse(*text, nullptr, false) : json();
    Container out;
    if (!content.is_object() || !out.Put({}, Kind::Part, {{std::string(kDocumentEntry), *text, 1}})) {
        return std::nullopt;
    }
    return out;
}

/// Lets `change` work on each document, and stores those for which it gives true.
template <class Change>
std::string ChangeDocuments(Container& container, bool& isChanged, const Change& change) {
    for (const auto& document : container.Documents()) {
        const auto text = container.Read(document.inside, MainEntry(document.kind));
        json content = text && !IsTooDeep(*text) ? json::parse(*text, nullptr, false) : json();
        if (!content.is_object()) {
            return "A document in this file cannot be read";
        }
        if (!change(document, content)) {
            continue;
        }
        const json version = content.value("version", json(1));
        if (!container.SetEntry(document.inside, {std::string(MainEntry(document.kind)), content.dump(1, ' ', false, json::error_handler_t::replace),
                                                  version.is_number_integer() ? version.get<int>() : 1})) {
            return kNoMemory;
        }
        isChanged = true;
    }
    return {};
}

/// Empties the number and the revision in the title block and the properties, wherever a document has them.
bool ForgetNumbers(json& document) {
    const auto forget = [](json& parent, const char* group, const char* inner, std::initializer_list<const char*> names) {
        const auto found = parent.is_object() ? parent.find(group) : parent.end();
        if (found == parent.end()) {
            return false;
        }
        json value = found->is_string() ? ValueFor<json>(found->get<std::string>()) : *found;
        json* place = &value;
        if (inner != nullptr) {
            const auto within = value.is_object() ? value.find(inner) : value.end();
            if (within == value.end()) {
                return false;
            }
            place = &*within;
        }
        bool isChanged = false;
        for (const char* name : names) {
            const auto text = place->is_object() ? place->find(name) : place->end();
            if (text != place->end() && *text != "") {
                *text = ""; // Programs expect it to be there.
                isChanged = true;
            }
        }
        if (isChanged) {
            *found = found->is_string() ? json(value.dump()) : std::move(value);
        }
        return isChanged;
    };
    const auto in = [&](const char* list, auto&&... rest) {
        const auto found = document.find(list);
        return found != document.end() && forget(*found, rest...);
    };
    const bool project = in("records", "project", nullptr, std::initializer_list<const char*>{"partNumber", "revision"});
    const bool titleBlock = in("properties", "drawing", "titleBlock", std::initializer_list<const char*>{"number", "revision"});
    return project || titleBlock;
}

} // namespace

std::string ChangeFileLinks(const fs::path& file, const NewLink& change) {
    if (IsInstructionAt(file)) {
        return ChangeInstructionLink(file, change);
    }
    std::string problem;
    auto container = LoadAny(file, problem);
    if (!container) {
        return problem;
    }
    const auto same = UnchangedIn(*container);
    bool isChanged = false;
    problem = ChangeDocuments(*container, isChanged, [&](const DocumentInFile& document, json& content) { return ChangeIn(document.kind, content, change); });
    if (!problem.empty() || !isChanged) {
        return problem;
    }
    return KeepUnchanged(*container, same) ? container->Save(file) : kNoMemory;
}

std::string MakeNewDesign(const fs::path& file, const std::function<bool(const std::string& link)>& isCopied) {
    if (IsInstructionAt(file)) {
        return {}; // It has no number and no revision of its own.
    }
    std::string problem;
    auto container = LoadAny(file, problem);
    if (!container) {
        return problem;
    }
    bool isChanged = false;
    problem = ChangeDocuments(*container, isChanged, [&](const DocumentInFile& document, json& content) {
        bool changes = ForgetNumbers(content);
        ForLinks(document.kind, content, [&](json& object, const char* field) {
            const auto link = LinkIn(object, field);
            const auto copy = link && isCopied(link->file) ? object.find("componentContent") : object.end();
            if (copy == object.end()) {
                return;
            }
            if (copy->is_string()) {
                container->RemoveEntry(document.inside, "linked/" + copy->get<std::string>() + std::string(kEnding));
            }
            object.erase(copy);
            changes = true;
        });
        return changes;
    });
    if (!problem.empty()) {
        return problem;
    }
    for (const auto& document : container->Documents()) {
        if (container->Read(document.inside, kReleasedEntry)) {
            container->RemoveEntry(document.inside, kReleasedEntry);
            isChanged = true;
        }
    }
    return isChanged ? container->Save(file) : std::string();
}

} // namespace spark3d::package
