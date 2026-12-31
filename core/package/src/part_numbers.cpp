#include "spark3d/package/part_numbers.hpp"

#include "spark3d/package/documents.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <optional>

namespace spark3d::package {

namespace {

using nlohmann::json;

constexpr const char* kProject = "project";
constexpr const char* kPartNumber = "partNumber";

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

std::string TextIn(const json& object, const char* name) {
    if (!object.is_object()) {
        return {};
    }
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

std::optional<json> Parsed(const std::optional<std::string>& text) {
    if (!text || IsTooDeep(*text)) {
        return std::nullopt;
    }
    json content = json::parse(*text, nullptr, false);
    return content.is_object() ? std::optional(std::move(content)) : std::nullopt;
}

std::string NumberOf(const json& document) {
    const std::string own = TextIn(MemberOf(MemberOf(document, "records"), kProject), kPartNumber);
    return !own.empty() ? own : TextIn(MemberOf(MemberOf(MemberOf(document, "properties"), "drawing"), "titleBlock"), "number");
}

} // namespace

std::map<std::string, std::string> PartNumbersIn(const std::filesystem::path& file) {
    std::map<std::string, std::string> numbers;
    const auto whole = Reader::OpenFile(file);
    if (!whole) {
        return numbers;
    }
    for (const auto& document : DocumentsIn(file)) {
        if (document.kind != Kind::Part && document.kind != Kind::Assembly) {
            continue;
        }
        if (const auto content = Parsed(whole->In(document.inside).Read(kDocumentEntry))) {
            numbers.emplace(document.inside, NumberOf(*content));
        }
    }
    return numbers;
}

std::string SetPartNumbers(const std::filesystem::path& file, const std::map<std::string, std::string>& numbers) {
    std::string problem;
    auto container = Container::Load(file, problem);
    if (!container) {
        return problem;
    }
    for (const auto& [inside, number] : numbers) {
        auto content = Parsed(container->Read(inside, kDocumentEntry));
        if (!content) {
            return "A part in this file cannot be read";
        }
        json project = MemberOf(MemberOf(*content, "records"), kProject);
        if (!project.is_object()) {
            project = json::object();
        }
        project[kPartNumber] = number;
        auto& records = (*content)["records"];
        if (!records.is_object()) {
            records = json::object();
        }
        records[kProject] = std::move(project);
        const json version = content->value("version", json(1));
        if (!container->SetEntry(inside, {std::string(kDocumentEntry), content->dump(1, ' ', false, json::error_handler_t::replace),
                                          version.is_number_integer() ? version.get<int>() : 1})) {
            return "There is not enough memory to pack the file";
        }
    }
    // A part that was released before is another one now.
    if (!RaiseRevisions(*container)) {
        return "There is not enough memory to pack the file";
    }
    return container->Save(file);
}

} // namespace spark3d::package
