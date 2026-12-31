#include "spark3d/package/property_texts.hpp"

#include "spark3d/package/documents.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <utility>

namespace spark3d::package {

namespace {

using nlohmann::json;

constexpr const char* kNoMemory = "There is not enough memory to pack the file";

/// A member that is JSON itself. Older files have it as a text.
json MemberOf(const json& object, const char* name) {
    if (!object.is_object()) {
        return {};
    }
    const auto found = object.find(name);
    if (found == object.end() || !found->is_string()) {
        return found == object.end() ? json() : *found;
    }
    const auto& text = found->get_ref<const std::string&>();
    return IsTooDeep(text) ? json() : json::parse(text, nullptr, false); // Also one that another program wrote in its own way
}

std::string TextIn(const json& object, const std::string& name) {
    if (!object.is_object()) {
        return {};
    }
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

std::string LowerCase(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return text;
}

std::string_view MainEntry(Kind kind) {
    return kind == Kind::Drawing ? kDrawingEntry : kDocumentEntry;
}

/// Where a drawing in a file of its own keeps the property. The others are for the user's own title blocks.
std::string BlockKey(const std::string& shown) {
    const std::string name = LowerCase(shown);
    return name == "title" ? "title" : name == "part number" ? "number" : name == "designer" ? "author" : std::string();
}

PropertyTexts FromBlock(const json& block) {
    PropertyTexts out;
    for (const char* shown : {"Title", "Part Number", "Designer"}) {
        if (auto text = TextIn(block, BlockKey(shown)); !text.empty()) {
            out[shown] = std::move(text);
        }
    }
    const json more = MemberOf(block, "more");
    if (more.is_object()) {
        for (const auto& [name, text] : more.items()) {
            if (text.is_string() && text != "") {
                out.try_emplace(name, text.get<std::string>());
            }
        }
    }
    return out;
}

PropertyTexts FromProject(const json& project) {
    PropertyTexts out;
    for (const auto& [shown, key] : kPropertyNames) {
        if (auto text = TextIn(project, std::string(key)); !text.empty()) {
            out[std::string(shown)] = std::move(text);
        }
    }
    const json own = MemberOf(project, "own");
    if (own.is_array()) {
        for (const auto& each : own) {
            if (auto name = TextIn(each, "name"), text = TextIn(each, "value"); !name.empty() && !text.empty()) {
                out.try_emplace(std::move(name), std::move(text));
            }
        }
    }
    return out;
}

bool SetInBlock(json& document, const PropertyTexts& texts) {
    json drawing = MemberOf(MemberOf(document, "properties"), "drawing");
    if (!drawing.is_object() || !MemberOf(drawing, "titleBlock").is_object()) {
        return false;
    }
    json& block = drawing["titleBlock"];
    const json before = block;
    for (const auto& [name, text] : texts) {
        if (const auto key = BlockKey(name); !key.empty()) {
            block[key] = text; // Programs expect it to be there, also when it is empty.
        } else if (!text.empty()) {
            block["more"][name] = text;
        } else if (block.contains("more") && block["more"].is_object()) {
            block["more"].erase(name);
        }
    }
    if (block == before) {
        return false;
    }
    json& place = document["properties"]["drawing"];
    place = place.is_string() ? json(drawing.dump(-1, ' ', false, json::error_handler_t::replace)) : std::move(drawing);
    return true;
}

void SetOwn(json& project, const std::string& name, const std::string& text) {
    json own = MemberOf(project, "own");
    if (!own.is_array()) {
        own = json::array();
    }
    const auto found = std::ranges::find_if(own, [&](const json& each) { return LowerCase(TextIn(each, "name")) == LowerCase(name); });
    if (found == own.end()) {
        if (!text.empty()) {
            own.push_back({{"name", name}, {"value", text}});
        }
    } else if (text.empty()) {
        own.erase(found);
    } else {
        (*found)["value"] = text;
    }
    if (own.empty()) {
        project.erase("own");
    } else {
        project["own"] = std::move(own);
    }
}

bool SetInProject(json& document, const PropertyTexts& texts) {
    json project = MemberOf(MemberOf(document, "records"), "project");
    if (!project.is_object()) {
        project = json::object();
    }
    const json before = project;
    for (const auto& [name, text] : texts) {
        const auto field = std::ranges::find_if(kPropertyNames, [&](const PropertyName& each) { return LowerCase(std::string(each.shown)) == LowerCase(name); });
        if (field == kPropertyNames.end()) {
            SetOwn(project, name, text);
        } else if (text.empty()) {
            project.erase(std::string(field->key));
        } else {
            project[std::string(field->key)] = text;
        }
    }
    if (project == before) {
        return false;
    }
    json& records = document["records"];
    if (!records.is_object()) {
        records = json::object();
    }
    records["project"] = std::move(project);
    return true;
}

std::optional<json> Parsed(const std::optional<std::string>& text) {
    if (!text || IsTooDeep(*text)) {
        return std::nullopt;
    }
    json content = json::parse(*text, nullptr, false);
    return content.is_object() ? std::optional(std::move(content)) : std::nullopt;
}

} // namespace

PropertyTexts PropertyTextsIn(const json& document, Kind kind) {
    auto project = FromProject(MemberOf(MemberOf(document, "records"), "project"));
    auto block = FromBlock(MemberOf(MemberOf(MemberOf(document, "properties"), "drawing"), "titleBlock"));
    auto& first = kind == Kind::Drawing ? block : project; // Where SetPropertyTexts writes
    first.merge(kind == Kind::Drawing ? project : block);
    return first;
}

PropertyTexts PropertyTextsOf(const std::filesystem::path& file) {
    const auto whole = Reader::OpenFile(file);
    const auto documents = whole ? DocumentsIn(file) : std::vector<DocumentInFile>{};
    const auto main = std::ranges::find(documents, std::string(), &DocumentInFile::inside);
    if (main == documents.end() || main->kind == Kind::Presentation) {
        return {};
    }
    const auto content = Parsed(whole->In({}).Read(MainEntry(main->kind)));
    if (!content) {
        return {};
    }
    return PropertyTextsIn(*content, main->kind);
}

std::string SetPropertyTexts(const std::filesystem::path& file, const PropertyTexts& texts) {
    std::string problem;
    auto container = Container::Load(file, problem);
    if (!container) {
        return problem;
    }
    const auto documents = container->Documents();
    const auto main = std::ranges::find(documents, std::string(), &DocumentInFile::inside);
    if (main == documents.end() || main->kind == Kind::Presentation) {
        return "This file has no properties";
    }
    const std::string entry(MainEntry(main->kind));
    auto content = Parsed(container->Read({}, entry));
    if (!content) {
        return "This file cannot be read";
    }
    if (!(main->kind == Kind::Drawing ? SetInBlock(*content, texts) : SetInProject(*content, texts))) {
        return {};
    }
    const json version = content->value("version", json(1));
    if (!container->SetEntry({}, {entry, content->dump(1, ' ', false, json::error_handler_t::replace), version.is_number_integer() ? version.get<int>() : 1})) {
        return kNoMemory;
    }
    // A part that was released before is another one now.
    return RaiseRevisions(*container) ? container->Save(file) : kNoMemory;
}

} // namespace spark3d::package
