#include "spark3d/package/file_names.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

namespace spark3d::package {

namespace {

char Small(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string Small(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](char c) { return Small(c); });
    return out;
}

bool IsThere(const std::filesystem::path& file) {
    std::error_code failed;
    return std::filesystem::exists(file, failed) && !failed;
}

} // namespace

OwnFile OwnFileOf(std::string_view name) {
    const auto dot = name.find_last_of("./\\");
    if (dot == std::string_view::npos || name[dot] != '.') {
        return OwnFile::None;
    }
    const auto ending = Small(name.substr(dot));
    const auto is = [&ending](std::string_view wanted) { return ending == Small(wanted); };
    return is(kPartEnding)                                          ? OwnFile::Part
           : is(kAssemblyEnding)                                    ? OwnFile::Assembly
           : is(kOldModelEnding)                                    ? OwnFile::Model
           : is(kDrawingEnding) || is(kOldDrawingEnding)            ? OwnFile::Drawing
           : is(kPresentationEnding) || is(kOldPresentationEnding) ? OwnFile::Presentation
                                                                    : OwnFile::None;
}

bool HasOldEnding(std::string_view name) {
    const auto text = Small(name);
    return text.ends_with(kOldModelEnding) || text.ends_with(kOldDrawingEnding) || text.ends_with(kOldPresentationEnding);
}

std::string OldNameOf(std::string_view name) {
    const auto kind = OwnFileOf(name);
    if (kind == OwnFile::None) {
        return {};
    }
    const auto ending = IsModel(kind) ? kOldModelEnding : kind == OwnFile::Drawing ? kOldDrawingEnding : kOldPresentationEnding;
    return std::string(name.substr(0, name.find_last_of('.'))) + std::string(ending);
}

std::string WithEndingLast(std::string_view name) {
    const auto open = name.rfind(" (");
    const auto dot = open == std::string_view::npos ? open : name.substr(0, open).find_last_of("./\\");
    if (dot == std::string_view::npos || dot == 0 || name[dot] != '.' || !name.ends_with(')')) {
        return std::string(name);
    }
    const auto number = name.substr(open + 2, name.size() - open - 3);
    const auto ending = name.substr(dot, open - dot);
    const bool isNumber = !number.empty() && std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; });
    // Not the size in "Plate 2.5 (1)"
    if (!isNumber || ending.size() < 2 || (ending[1] >= '0' && ending[1] <= '9') || ending.find(' ') != std::string_view::npos) {
        return std::string(name);
    }
    return std::string(name.substr(0, dot)).append(name.substr(open)).append(ending);
}

OwnFile OwnFileAt(const std::filesystem::path& file) {
    const auto name = file.filename().u8string(); // string() can fail on Windows
    return OwnFileOf(std::string(name.begin(), name.end()));
}

std::filesystem::path PresentFile(const std::filesystem::path& file) {
    const auto text = file.extension().u8string();
    const auto ending = Small(std::string(text.begin(), text.end()));
    std::vector<std::string_view> now;
    if (ending == kOldModelEnding) {
        now = {kPartEnding, kAssemblyEnding};
    } else if (ending == kOldDrawingEnding) {
        now = {kDrawingEnding};
    } else if (ending == kOldPresentationEnding) {
        now = {kPresentationEnding};
    }
    if (now.empty() || IsThere(file)) {
        return file;
    }
    for (const auto wanted : now) {
        for (const auto& each : {std::string(wanted), Small(wanted)}) { // Not the same file on Linux
            auto renamed = file;
            if (IsThere(renamed.replace_extension(each))) {
                return renamed;
            }
        }
    }
    return file;
}

} // namespace spark3d::package
