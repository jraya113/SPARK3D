#include "spark3d/package/instruction_link.hpp"

#include "spark3d/package/file_names.hpp"
#include "spark3d/package/safe_file.hpp"
#include "spark3d/package/writer.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace spark3d::package {

namespace {

using Json = nlohmann::ordered_json; // Keeps the order of the values.

constexpr std::string_view kProjectEntry = "project.json";

std::string EndingOf(std::string_view name) {
    const auto dot = name.find_last_of("./\\");
    std::string ending(dot == std::string_view::npos || name[dot] != '.' ? std::string_view() : name.substr(dot));
    std::ranges::transform(ending, ending.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return ending;
}

/// So no instruction can take other files into a vault, or make a program ask another computer for one.
bool IsModelLink(const std::string& path) {
    constexpr std::array<std::string_view, 6> kOthers{".step", ".stp", ".iges", ".igs", ".brep", ".brp"};
    const bool isRelative = !path.empty() && path.front() != '/' &&
                            std::ranges::all_of(path, [](char c) { return static_cast<unsigned char>(c) >= 0x20 && c != '\\' && c != ':'; });
    return isRelative && (OwnFileOf(path) != OwnFile::None || std::ranges::find(kOthers, EndingOf(path)) != kOthers.end());
}

Json ProjectIn(const std::optional<Reader>& reader) {
    const auto text = reader ? reader->Read(kProjectEntry) : std::nullopt;
    return text && !IsTooDeep(*text) ? Json::parse(*text, nullptr, false) : Json();
}

/// model.source of the project, or null
Json* SourceIn(Json& project) {
    Json* at = &project;
    for (const char* name : {"model", "source"}) {
        const auto found = at->is_object() ? at->find(name) : at->end();
        if (!at->is_object() || found == at->end()) {
            return nullptr;
        }
        at = &*found;
    }
    return at->is_object() ? at : nullptr;
}

std::string TextIn(const Json& object, const char* name) {
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

} // namespace

bool IsInstruction(std::string_view name) { return EndingOf(name) == kInstructionEnding; }

bool IsInstructionAt(const std::filesystem::path& file) {
    const auto name = file.filename().u8string(); // string() can fail on Windows
    return IsInstruction(std::string(name.begin(), name.end()));
}

std::optional<InstructionLink> InstructionLinkIn(const std::filesystem::path& file) {
    Json project = ProjectIn(Reader::OpenFile(file));
    const Json* source = SourceIn(project);
    if (!source) {
        return std::nullopt;
    }
    InstructionLink link{TextIn(*source, "path"), TextIn(*source, "sha256")};
    return IsModelLink(link.path) ? std::optional(std::move(link)) : std::nullopt;
}

std::string ChangeInstructionLink(const std::filesystem::path& file, const NewLink& change) {
    const auto reader = Reader::OpenFile(file);
    if (!reader) {
        return {}; // Not a file from Instructor, so there is no link to correct.
    }
    Json project = ProjectIn(reader);
    Json* source = SourceIn(project);
    const std::string before = source ? TextIn(*source, "path") : std::string();
    const std::string now = IsModelLink(before) ? change(before) : before;
    if (now == before) {
        return {};
    }
    (*source)["path"] = now;
    Writer writer;
    for (const auto& name : reader->Names()) {
        const auto entry = name == kProjectEntry ? Pack({name, project.dump(1, ' ', false, Json::error_handler_t::replace), 0}) : reader->ReadPacked(name);
        if (!entry || !writer.Add(*entry)) {
            return "A part of this file cannot be read: " + name;
        }
    }
    return WriteSafely(file, std::move(writer).Finish());
}

} // namespace spark3d::package
