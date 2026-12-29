#include "spark3d/package/file_names.hpp"

#include "spark3d/package/documents.hpp"

#include <algorithm>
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

std::string_view WordFor(OwnFile kind) {
    return kind == OwnFile::Assembly       ? "Assembly"
           : kind == OwnFile::Drawing      ? "Drawing"
           : kind == OwnFile::Presentation ? "Presentation"
                                           : "Part";
}

} // namespace

OwnFile OwnFileOf(std::string_view name) {
    const auto dot = name.find_last_of("./\\");
    if (dot == std::string_view::npos || name[dot] != '.') {
        return OwnFile::None;
    }
    const auto ending = Small(name.substr(dot));
    const auto is = [&ending](std::string_view wanted) { return ending == Small(wanted); };
    return is(kEnding)                                               ? OwnFile::Any
           : is(kFormerAssemblyEnding)                                  ? OwnFile::Assembly
           : is(kOldModelEnding)                                        ? OwnFile::Model
           : is(kFormerDrawingEnding) || is(kOldDrawingEnding)           ? OwnFile::Drawing
           : is(kFormerPresentationEnding) || is(kOldPresentationEnding) ? OwnFile::Presentation
                                                                         : OwnFile::None;
}

OwnFile OwnFileAt(const std::filesystem::path& file) {
    const auto name = file.filename().u8string(); // string() can fail on Windows
    const auto byName = OwnFileOf(std::string(name.begin(), name.end()));
    if (byName != OwnFile::Any) {
        return byName;
    }
    switch (const auto kind = KindAt(file); kind.value_or(Kind::Part)) {
    case Kind::Assembly: return OwnFile::Assembly;
    case Kind::Drawing: return OwnFile::Drawing;
    case Kind::Presentation: return OwnFile::Presentation;
    default: return kind ? OwnFile::Part : OwnFile::Any;
    }
}

bool HasOldEnding(std::string_view name) {
    const auto kind = OwnFileOf(name);
    return kind != OwnFile::None && kind != OwnFile::Any;
}

std::vector<std::string> OldNamesOf(std::string_view name) {
    std::vector<std::string> out;
    if (OwnFileOf(name) != OwnFile::None) {
        const std::string base(name.substr(0, name.find_last_of('.')));
        for (const auto ending : {kFormerAssemblyEnding, kFormerDrawingEnding, kFormerPresentationEnding, kOldModelEnding,
                                  kOldDrawingEnding, kOldPresentationEnding}) {
            out.push_back(base + std::string(ending));
        }
    }
    return out;
}

std::string NameWithKind(std::string_view name, OwnFile kind) {
    return std::string(name) + " " + std::string(WordFor(kind));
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

std::filesystem::path PresentFile(const std::filesystem::path& file) {
    const auto place = PlaceOf(file);
    if (!place.IsMain()) {
        return AddressOf({PresentFile(place.file), place.inside});
    }
    const auto name = file.filename().u8string();
    const std::string text(name.begin(), name.end());
    if (!HasOldEnding(text) || IsThere(file)) {
        return file;
    }
    const auto wanted = OwnFileOf(text);
    const std::string base = text.substr(0, text.find_last_of('.'));
    std::vector<std::string> names{base + std::string(kEnding)};
    if (wanted == OwnFile::Model) {
        names.insert(names.end(), {base + std::string(kFormerAssemblyEnding), NameWithKind(base, OwnFile::Part) + std::string(kEnding),
                                   NameWithKind(base, OwnFile::Assembly) + std::string(kEnding)});
    } else {
        names.push_back(NameWithKind(base, wanted) + std::string(kEnding));
        names.push_back(base + std::string(wanted == OwnFile::Drawing        ? kFormerDrawingEnding
                                           : wanted == OwnFile::Presentation ? kFormerPresentationEnding
                                                                             : kFormerAssemblyEnding));
    }
    for (const auto& each : names) {
        const auto dot = each.find_last_of('.');
        for (const auto& spelled : {each, each.substr(0, dot) + Small(each.substr(dot))}) { // Not the same file on Linux
            const auto found = file.parent_path() / std::filesystem::path(std::u8string(spelled.begin(), spelled.end()));
            if (IsThere(found) && CanBe(OwnFileAt(found), wanted)) {
                return found;
            }
        }
    }
    return file;
}

} // namespace spark3d::package
