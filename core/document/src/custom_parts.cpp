#include "spark3d/document/custom_parts.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/safe_file.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

namespace spark3d::document {

namespace {

using Parts = std::vector<CustomPart>;
using kernel::Result;

constexpr std::string_view kList = "content-center.json";
constexpr int kVersion = 1;
constexpr std::uintmax_t kMostBytes = 32U << 20U;
constexpr std::size_t kLongestText = 2000;
constexpr std::size_t kLongestName = 120;

struct Text {
    const char* key;
    std::string CustomPart::*text;
};
constexpr std::array<Text, 7> kTexts{{{"file", &CustomPart::file},
                                      {"name", &CustomPart::name},
                                      {"process", &CustomPart::process},
                                      {"number", &CustomPart::number},
                                      {"supplier", &CustomPart::supplier},
                                      {"notes", &CustomPart::notes},
                                      {"material", &CustomPart::material}}};

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

/// A file right in the folder. The list can come from someone else, so it must not lead anywhere else.
bool IsPlainName(const std::string& file) {
    return file.size() > package::kEnding.size() && file.size() <= 255 && file.front() != '.' && file.find_first_of("/\\:") == std::string::npos &&
           std::none_of(file.begin(), file.end(), [](unsigned char c) { return c < 32; }) && package::OwnFileOf(file) == package::OwnFile::Any;
}

/// Without what some system does not allow in the name of a file
std::string AsFileName(const std::string& name) {
    std::string out;
    for (const char c : name) {
        const auto code = static_cast<unsigned char>(c);
        const bool isFine = code >= 128 || std::isalnum(code) != 0 || std::string_view(" -_()+,").find(c) != std::string_view::npos;
        out += isFine ? c : '-';
    }
    const auto first = out.find_first_not_of(' ');
    out = first == std::string::npos ? std::string("Part") : out.substr(first, out.find_last_not_of(' ') - first + 1);
    // Windows keeps these for devices.
    const std::string low = Lower(out);
    const bool isDevice = low == "con" || low == "prn" || low == "aux" || low == "nul" ||
                          (low.size() == 4 && (low.starts_with("com") || low.starts_with("lpt")) && std::isdigit(static_cast<unsigned char>(low[3])) != 0);
    return isDevice ? "Part " + out : out;
}

void PutTexts(DocumentState& state, const CustomPart& part, const std::optional<materials::Material>& material) {
    auto& record = state.records[std::string(kProjectRecord)];
    auto properties = ParseProjectProperties(record);
    properties.partNumber = part.number;
    properties.vendor = part.supplier;
    if (!part.notes.empty()) {
        properties.description = part.notes;
    }
    record = ProjectPropertiesText(properties);
    if (material) {
        state.properties["material"] = material->name;
        state.properties["materialData"] = materials::WriteCsv(std::array{*material});
    }
}

std::string MaterialIn(const DocumentState& state) {
    const auto found = state.properties.find("material");
    return found == state.properties.end() ? std::string() : found->second;
}

} // namespace

std::string ProblemWith(const CustomPart& part) {
    const auto isBlank = [](const std::string& text) { return text.find_first_not_of(' ') == std::string::npos; };
    if (isBlank(part.name)) {
        return "Give the part a name";
    }
    if (isBlank(part.process)) {
        return "Say how the part is made";
    }
    if (part.name.size() > kLongestName || part.process.size() > kLongestName) {
        return "The name or the process is too long";
    }
    const bool isLong = std::any_of(kTexts.begin(), kTexts.end(), [&](const auto& each) { return (part.*each.text).size() > kLongestText; });
    return isLong ? "One of the texts is too long" : "";
}

std::filesystem::path CustomPartFolder::PathOf(const CustomPart& part) const {
    return folder_ / ComponentPath(part.file);
}

Result<Parts> CustomPartFolder::List() const {
    using Out = Result<Parts>;
    const auto file = folder_ / kList;
    std::error_code failed;
    const auto size = std::filesystem::file_size(file, failed);
    if (failed) {
        // Only a list that is not there may be made anew.
        return failed == std::errc::no_such_file_or_directory || failed == std::errc::not_a_directory
                   ? Out::Success({})
                   : Out::Failure("The list of custom parts cannot be read: " + failed.message());
    }
    std::ifstream in(file, std::ios::binary);
    const std::string text = size <= kMostBytes ? std::string(std::istreambuf_iterator<char>(in), {}) : std::string();
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!in || !j.is_object() || !j.contains("parts") || !j["parts"].is_array()) {
        return Out::Failure("The list of custom parts is damaged");
    }
    if (const auto version = j.find("version"); version == j.end() || !version->is_number_integer() || version->get<double>() > kVersion) {
        return Out::Failure("The list of custom parts was made by a newer version of Spark Designer");
    }
    Parts parts;
    for (const auto& row : j["parts"]) {
        CustomPart part;
        for (const auto& [key, member] : kTexts) {
            if (row.is_object() && row.contains(key) && row[key].is_string()) {
                part.*member = row[key].get<std::string>();
            }
        }
        if (IsPlainName(part.file) && ProblemWith(part).empty()) {
            parts.push_back(std::move(part));
        }
    }
    std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return std::pair(Lower(a.process), Lower(a.name)) < std::pair(Lower(b.process), Lower(b.name)); });
    return Out::Success(std::move(parts));
}

Result<bool> CustomPartFolder::Write(const Parts& parts) const {
    nlohmann::json rows = nlohmann::json::array();
    for (const auto& part : parts) {
        nlohmann::json row;
        for (const auto& [key, member] : kTexts) {
            if (!(part.*member).empty()) {
                row[key] = part.*member;
            }
        }
        rows.push_back(std::move(row));
    }
    const nlohmann::json j{{"version", kVersion}, {"parts", std::move(rows)}};
    const auto error = package::WriteSafely(folder_ / kList, j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace), package::Backup::None);
    return error.empty() ? Result<bool>::Success(true) : Result<bool>::Failure(error);
}

std::string CustomPartFolder::NewFileFor(const std::string& name) const {
    const std::string base = AsFileName(name);
    std::string file = base + std::string(package::kEnding);
    std::error_code failed;
    for (int i = 2; std::filesystem::exists(folder_ / ComponentPath(file), failed); ++i) {
        file = base + " (" + std::to_string(i) + ")" + std::string(package::kEnding);
    }
    return file;
}

Result<CustomPart> CustomPartFolder::Add(DocumentState state, CustomPart part, const std::optional<materials::Material>& material, bool replace) const {
    using Out = Result<CustomPart>;
    if (auto problem = ProblemWith(part); !problem.empty()) {
        return Out::Failure(std::move(problem));
    }
    auto parts = List();
    if (!parts) {
        return Out::Failure(parts.error);
    }
    const auto old = std::find_if(parts.value.begin(), parts.value.end(), [&](const auto& each) { return Lower(each.name) == Lower(part.name); });
    if (old != parts.value.end() && !replace) {
        return Out::Failure("The Content Center already has a part named " + old->name);
    }
    std::error_code failed;
    std::filesystem::create_directories(folder_, failed);
    if (failed) {
        return Out::Failure("The folder of the Content Center cannot be made: " + failed.message());
    }
    part.file = old != parts.value.end() ? old->file : NewFileFor(part.name);
    PutTexts(state, part, material);
    part.material = MaterialIn(state);
    // The copy has to work without the files that the document links.
    if (const auto saved = SaveDocument(state, PathOf(part), LinkedCopies::Keep); !saved) {
        return Out::Failure(saved.error);
    }
    if (old != parts.value.end()) {
        *old = part;
    } else {
        parts.value.push_back(part);
    }
    const auto written = Write(parts.value);
    return written ? Out::Success(std::move(part)) : Out::Failure(written.error);
}

Result<CustomPart> CustomPartFolder::Change(const CustomPart& part, const std::optional<materials::Material>& material) const {
    using Out = Result<CustomPart>;
    if (auto problem = ProblemWith(part); !problem.empty()) {
        return Out::Failure(std::move(problem));
    }
    auto parts = List();
    if (!parts) {
        return Out::Failure(parts.error);
    }
    const auto old = std::find_if(parts.value.begin(), parts.value.end(), [&](const auto& each) { return each.file == part.file; });
    if (old == parts.value.end()) {
        return Out::Failure("The part is no longer in the Content Center");
    }
    if (std::any_of(parts.value.begin(), parts.value.end(), [&](const auto& each) { return each.file != part.file && Lower(each.name) == Lower(part.name); })) {
        return Out::Failure("The Content Center already has a part named " + part.name);
    }
    auto state = LoadDocument(PathOf(part));
    if (!state) {
        return Out::Failure(state.error);
    }
    PutTexts(state.value, part, material);
    if (const auto saved = SaveDocument(state.value, PathOf(part)); !saved) {
        return Out::Failure(saved.error);
    }
    *old = part;
    old->material = MaterialIn(state.value);
    CustomPart changed = *old;
    const auto written = Write(parts.value);
    return written ? Out::Success(std::move(changed)) : Out::Failure(written.error);
}

Result<bool> CustomPartFolder::Remove(const std::string& file) const {
    auto parts = List();
    if (!parts) {
        return Result<bool>::Failure(parts.error);
    }
    std::erase_if(parts.value, [&](const auto& each) { return each.file == file; });
    return Write(parts.value);
}

} // namespace spark3d::document
