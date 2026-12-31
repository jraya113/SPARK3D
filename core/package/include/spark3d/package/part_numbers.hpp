#pragma once

#include <filesystem>
#include <map>
#include <string>

// The part numbers that the parts and assemblies of a file say themselves, so that a vault can give numbers to those
// that have none.
namespace spark3d::package {

/// By the places as in Place::inside, with an empty text for a document without a number. The number of the title block counts
/// too. Drawings and presentations are left out. Empty for a file that is no package or is damaged.
[[nodiscard]] std::map<std::string, std::string> PartNumbersIn(const std::filesystem::path& file);

/// Writes these numbers into the properties of the documents at these places. Gives what went wrong, or nothing.
[[nodiscard]] std::string SetPartNumbers(const std::filesystem::path& file, const std::map<std::string, std::string>& numbers);

} // namespace spark3d::package
