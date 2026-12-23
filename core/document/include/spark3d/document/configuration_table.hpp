#pragma once

#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Several configurations of one part, such as its sizes. Zero Qt dependencies.
namespace spark3d::document {

struct FeatureNode;

/// One version of the part, such as one size.
struct Configuration {
    std::string name;
    std::map<std::string, std::string> parameters; // Formula by parameter name
    std::map<std::string, bool> suppressed;        // By feature ID
    std::map<std::string, std::string> properties{}; // By name, see ConfigurationTable::properties
    std::map<std::string, std::string> versions{};   // By feature ID, see ConfigurationTable::components

    bool operator==(const Configuration&) const = default;
};

/// The configurations of a part, one row each. Every row has a value for every column. The columns say
/// what differs between them, and everything else is the same in all of them.
struct ConfigurationTable {
    std::vector<std::string> parameters; // Columns that hold a parameter
    std::vector<std::string> features;   // Columns that say whether a feature is suppressed, by ID
    std::vector<Configuration> rows;
    std::string active; // The one that the document shows
    /// Columns that hold a text of DocumentState::properties, such as the material. An empty cell means
    /// the one of the document.
    /// Any other name is a property of the document, such as "Part Number".
    std::vector<std::string> properties{};
    /// Columns that say which version a placed or derived part has, by the ID of the feature. The cells are
    /// as FeatureNode::componentConfiguration. So an assembly can be a family too.
    std::vector<std::string> components{};

    [[nodiscard]] const Configuration* Find(std::string_view name) const;
    [[nodiscard]] Configuration* Find(std::string_view name);
    bool operator==(const ConfigurationTable&) const = default;
};

/// The columns that `properties` of a table can have.
inline constexpr const char* kMaterialColumn = "material";
inline constexpr const char* kAppearanceColumn = "appearance";
[[nodiscard]] inline bool IsLookColumn(std::string_view name) { return name == kMaterialColumn || name == kAppearanceColumn; }

/// Why the names of the rows cannot be used, or empty.
[[nodiscard]] std::string CheckConfigurationNames(const ConfigurationTable& table);

/// A table from the cells of a sheet. The first row has the headings: the name of the configuration, then
/// parameters such as "Width" or "Width [in]", features such as "Include Hole1" with yes or no, and
/// "Material" or "Appearance", properties such as "Property Part Number", and placed parts such as "Version Frame:1".
[[nodiscard]] kernel::Result<ConfigurationTable> ConfigurationsFromSheet(
    const SheetCells& cells, const std::vector<FeatureNode>& features);

/// Reads an Excel (.xlsx) or CSV file. Of an Excel file it takes the sheet "Configurations", or the first one.
[[nodiscard]] kernel::Result<ConfigurationTable> ReadConfigurationSheet(
    const std::filesystem::path& file, const std::vector<FeatureNode>& features);

/// Writes an Excel (.xlsx) or CSV file that ReadConfigurationSheet reads back.
[[nodiscard]] kernel::Result<bool> WriteConfigurationSheet(
    const ConfigurationTable& table, const std::vector<FeatureNode>& features, const std::filesystem::path& file);

} // namespace spark3d::document
