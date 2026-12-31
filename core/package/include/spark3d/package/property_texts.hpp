#pragma once

#include "spark3d/package/manifest.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>

// What a document says about itself, such as who sells the part, for programs that work with files and not with shapes.
namespace spark3d::package {

/// A property that every part and assembly can have, as the user sees it and as the file calls it
struct PropertyName {
    std::string_view shown;
    std::string_view key;
};
/// The same as the properties of a document in core/document. Its revision is left out, because releases give it.
inline constexpr std::array<PropertyName, 17> kPropertyNames{{
    {"Part Number", "partNumber"},   {"Title", "title"},          {"Description", "description"}, {"Comments", "comments"},
    {"Stock Number", "stockNumber"}, {"Vendor", "vendor"},        {"Cost", "cost"},               {"Designer", "designer"},
    {"Engineer", "engineer"},        {"Checked By", "checkedBy"}, {"Approved By", "approvedBy"},  {"Status", "status"},
    {"Project", "project"},          {"Company", "company"},      {"Keywords", "keywords"},       {"Created", "created"},
    {"Link", "link"},
}};

/// By the shown names, without empty ones
using PropertyTexts = std::map<std::string, std::string>;

/// From the JSON of a document of this kind: its properties, also those that the user named, and those that only the title
/// block of its drawing has. A text that is put together from others, which starts with "=", stays as it was typed.
[[nodiscard]] PropertyTexts PropertyTextsIn(const nlohmann::json& document, Kind kind);
/// Of the main document in a file, a drawing too: its title block. Empty for a file without properties.
[[nodiscard]] PropertyTexts PropertyTextsOf(const std::filesystem::path& file);

/// Writes these texts into the main document of the file, and takes the empty ones away. A name that is none of
/// kPropertyNames becomes a property that the user named. Gives what went wrong, or nothing. The file stays as it is when
/// it has these texts already.
[[nodiscard]] std::string SetPropertyTexts(const std::filesystem::path& file, const PropertyTexts& texts);

} // namespace spark3d::package
