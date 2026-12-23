#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

// A drawing in a file of its own shows parts and assemblies that stay in theirs.
// core/package/FILE_FORMAT.md describes the file.
namespace spark3d::document {

/// The version that this program writes. Raise it when an older program could misread a new file.
inline constexpr int kSheetFileVersion = 1;

/// Extension of drawings, with the dot.
inline constexpr std::string_view kSheetFileExtension = ".spark3ddraw";

struct SheetFile {
    /// What the drawing shows, by the number that its views have for it. Like ComponentFileName. Beside
    /// the drawing, all can move together.
    std::map<int, std::string> models;
    std::map<std::string, std::string> records;    // Like DocumentState::records, such as the unit
    std::map<std::string, std::string> properties; // Like DocumentState::properties, with the drawing itself
};

[[nodiscard]] kernel::Result<bool> SaveSheetFile(const SheetFile& sheets, const std::filesystem::path& path);
/// Fails on a file that is not a drawing, on a newer version and on incomplete content. Does not look at
/// the models.
[[nodiscard]] kernel::Result<SheetFile> LoadSheetFile(const std::filesystem::path& path);

} // namespace spark3d::document
