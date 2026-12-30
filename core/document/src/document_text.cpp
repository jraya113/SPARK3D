#include "document_text.hpp"

#include "linked_copies.hpp"

#include "file_bytes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/json_texts.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

using nlohmann::json;

namespace {

bool HasParts(const json& content) {
    const auto features = content.find("features");
    return features != content.end() && features->is_array() &&
           std::any_of(features->begin(), features->end(), [](const json& f) { return f.is_object() && f.value("type", json()) == "Component"; });
}

} // namespace

std::string_view MainEntry(package::Kind kind) {
    return kind == package::Kind::Drawing ? package::kDrawingEntry : kind == package::Kind::Presentation ? package::kPresentationEntry : package::kDocumentEntry;
}

std::string NameOf(const std::filesystem::path& path) {
    const auto name = path.filename().u8string();
    return {name.begin(), name.end()};
}

std::string StemOf(const std::string& file) {
    const auto name = ComponentPath(file).stem().u8string();
    return {name.begin(), name.end()};
}

DocumentText ReadText(const std::string& file) {
    const auto path = ComponentPath(file);
    DocumentText out;
    const auto kind = package::KindAt(path);
    out.kind = kind.value_or(package::Kind::Part);
    auto opened = OpenEntries(path, MainEntry(out.kind), "document");
    if (!opened) {
        throw std::runtime_error(NameOf(path) + ": " + opened.error);
    }
    out.content = json::parse(opened.value.text, nullptr, false);
    if (!out.content.is_object()) {
        throw std::runtime_error(NameOf(path) + " is damaged: its content cannot be read");
    }
    out.version = package::WholeNumber(out.content, "version", 1);
    out.isAlone = !opened.value.entries;
    if (!kind && HasParts(out.content)) {
        out.kind = package::Kind::Assembly;
    }
    return out;
}

package::Entry EntryOf(const DocumentText& text) {
    return {std::string(MainEntry(text.kind)), text.content.dump(1), text.version};
}

void ChangeLinks(DocumentText& text, const std::function<std::string(const std::string&)>& change) {
    const auto changeIn = [&](json& object, const char* field) {
        const auto name = object.is_object() ? object.find(field) : object.end();
        if (name == object.end() || !name->is_string()) {
            return;
        }
        const auto& old = name->get_ref<const std::string&>();
        if (!old.empty() && !generators::IsLibraryKey(old)) {
            *name = change(old);
            if (name->get_ref<const std::string&>().starts_with('#')) {
                object.erase("componentContent"); // A part of the same file needs no copy.
            }
        }
    };
    const auto changeInEach = [&](const char* list, const char* field) {
        if (const auto found = text.content.find(list); found != text.content.end() && found->is_array()) {
            for (auto& each : *found) {
                changeIn(each, field);
            }
        }
    };
    if (text.kind == package::Kind::Presentation) {
        changeIn(text.content, "model");
        return;
    }
    if (text.kind == package::Kind::Drawing) {
        changeInEach("models", "file");
        return;
    }
    changeInEach("features", "component");
}

std::vector<std::string> LinksOf(DocumentText text, const std::string& file) {
    std::vector<std::string> out;
    ChangeLinks(text, [&](const std::string& name) {
        auto whole = LinkedFile(ComponentPath(file), name);
        if (std::find(out.begin(), out.end(), whole) == out.end()) {
            out.push_back(std::move(whole));
        }
        return name;
    });
    return out;
}

std::vector<std::string> CopiedLinksOf(const DocumentText& text, const std::string& file) {
    std::vector<std::string> out;
    const auto features = text.content.find("features");
    if (text.isAlone || features == text.content.end() || !features->is_array()) {
        return out;
    }
    const auto entries = package::OpenAt(ComponentPath(file));
    for (const auto& feature : *features) {
        const auto content = feature.is_object() ? feature.value("componentContent", json()) : json();
        const auto name = content.is_string() ? feature.value("component", json()) : json();
        if (entries && name.is_string() && entries->Has(CopyEntry(content.get<std::string>()))) {
            out.push_back(LinkedFile(ComponentPath(file), name.get<std::string>()));
        }
    }
    return out;
}

void ChangePointClouds(DocumentText& text, const std::string& from, const std::filesystem::path& to) {
    const auto records = text.content.find("records");
    if (records == text.content.end() || !records->is_object()) {
        return;
    }
    const std::string name(kPointCloudsRecord);
    if (const auto found = records->find(name); found != records->end()) {
        std::map<std::string, std::string> clouds{{name, package::TextFrom(*found)}};
        FindPointClouds(clouds, ComponentPath(from));
        NamePointCloudsFrom(clouds, to);
        if (const auto changed = clouds.find(name); changed != clouds.end()) {
            *found = package::ValueFor<json>(changed->second);
        }
    }
}

} // namespace spark3d::document
