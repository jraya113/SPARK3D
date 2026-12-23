#include "spark3d/document/configuration_table.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/document_types.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

constexpr std::size_t kMostConfigurations = 1000;
constexpr const char* kSheetName = "Configurations";
constexpr std::string_view kInclude = "include ";
constexpr std::string_view kProperty = "property ";
constexpr std::string_view kVersion = "version ";

const std::string& NameOf(const FeatureNode& f) {
    return f.name.empty() ? f.id : f.name;
}

template <typename Rows>
auto* FindRow(Rows& rows, std::string_view name) {
    const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.name == name; });
    return it == rows.end() ? nullptr : &*it;
}

struct Column {
    std::string parameter; // Empty for a feature
    std::string unit;
    std::string featureId;
    std::string property;
    std::string component;
};

/// "Width [in]" or "Width (in)" is the parameter Width in inches.
kernel::Result<Column> ReadColumn(std::string_view heading, const std::vector<FeatureNode>& features) {
    using Out = kernel::Result<Column>;
    Column column;
    const std::string lower = ToLower(std::string(heading));
    if (lower.starts_with(kProperty)) {
        column.property = Trimmed(heading.substr(kProperty.size()));
        return Out::Success(std::move(column));
    }
    const bool isVersion = lower.starts_with(kVersion);
    if (isVersion || lower.starts_with(kInclude)) {
        const auto name = Trimmed(heading.substr(isVersion ? kVersion.size() : kInclude.size()));
        const std::string wanted = ToLower(std::string(name));
        auto& id = isVersion ? column.component : column.featureId;
        for (const auto& f : features) {
            if (ToLower(NameOf(f)) != wanted) {
                continue;
            }
            if (!id.empty()) {
                return Out::Failure("Two features are called '" + NameOf(f) + "'. Rename one of them first");
            }
            id = f.id;
        }
        return id.empty() ? Out::Failure("There is no feature '" + std::string(name) + "'") : Out::Success(std::move(column));
    }
    if (IsLookColumn(lower)) {
        column.property = lower;
        return Out::Success(std::move(column));
    }
    const auto open = heading.find_first_of("[(");
    if (open != std::string_view::npos && (heading.back() == ']' || heading.back() == ')')) {
        column.unit = Trimmed(heading.substr(open + 1, heading.size() - open - 2));
        heading = Trimmed(heading.substr(0, open));
    }
    column.parameter = heading;
    return Out::Success(std::move(column));
}

/// Whether the text of a cell keeps the feature in the part.
std::optional<bool> ReadIncluded(std::string_view cell) {
    constexpr std::array<std::string_view, 6> kYes{"", "yes", "y", "true", "1", "x"};
    constexpr std::array<std::string_view, 5> kNo{"no", "n", "false", "0", "suppressed"};
    const std::string text = ToLower(std::string(cell));
    if (std::find(kYes.begin(), kYes.end(), text) != kYes.end()) {
        return true;
    }
    return std::find(kNo.begin(), kNo.end(), text) != kNo.end() ? std::optional(false) : std::nullopt;
}

} // namespace

const Configuration* ConfigurationTable::Find(std::string_view name) const {
    return FindRow(rows, name);
}

Configuration* ConfigurationTable::Find(std::string_view name) {
    return FindRow(rows, name);
}

std::string CheckConfigurationNames(const ConfigurationTable& table) {
    if (table.rows.size() > kMostConfigurations) {
        return "The table has more than " + std::to_string(kMostConfigurations) + " configurations";
    }
    std::set<std::string> used;
    for (const auto& row : table.rows) {
        if (Trimmed(row.name).empty()) {
            return "Every configuration needs a name";
        }
        if (Trimmed(row.name).size() != row.name.size()) {
            return "The name '" + row.name + "' starts or ends with a space";
        }
        // Exported files are named after the configurations, and some systems ignore case there.
        if (!used.insert(ToLower(row.name)).second) {
            return "Two configurations are called '" + row.name + "'";
        }
    }
    return {};
}

kernel::Result<ConfigurationTable> ConfigurationsFromSheet(
    const SheetCells& cells, const std::vector<FeatureNode>& features) {
    using Out = kernel::Result<ConfigurationTable>;
    const auto isEmpty = [](const std::vector<std::string>& row) {
        return std::all_of(row.begin(), row.end(), [](const auto& cell) { return Trimmed(cell).empty(); });
    };
    ConfigurationTable table;
    std::vector<Column> columns; // The first cell of a row is its name.
    bool hasHeading = false;
    for (std::size_t i = 0; i < cells.rows.size(); ++i) {
        const auto& row = cells.rows[i];
        if (isEmpty(row) || CellAt(row, 0).starts_with('#')) {
            continue;
        }
        if (!std::exchange(hasHeading, true)) {
            for (std::size_t c = 1; c < row.size(); ++c) {
                const auto heading = CellAt(row, c);
                auto column = heading.empty() ? kernel::Result<Column>::Success({}) : ReadColumn(heading, features);
                if (!column) {
                    return Out::Failure(column.error);
                }
                if (!column.value.parameter.empty()) {
                    table.parameters.push_back(column.value.parameter);
                } else if (!column.value.featureId.empty()) {
                    table.features.push_back(column.value.featureId);
                } else if (!column.value.property.empty()) {
                    table.properties.push_back(column.value.property);
                } else if (!column.value.component.empty()) {
                    table.components.push_back(column.value.component);
                }
                columns.push_back(std::move(column.value));
            }
            continue;
        }
        Configuration version;
        version.name = CellAt(row, 0);
        const std::string where = "Row " + std::to_string(i + 1) + ": ";
        if (version.name.empty()) {
            return Out::Failure(where + "the name of the configuration is missing");
        }
        for (std::size_t c = 0; c < columns.size(); ++c) {
            const auto cell = CellAt(row, c + 1);
            if (!columns[c].parameter.empty() && !cell.empty()) {
                auto formula = FormulaOf(cell, columns[c].unit, cells.decimalComma);
                if (!formula) {
                    return Out::Failure(where + columns[c].parameter + ": " + formula.error);
                }
                version.parameters[columns[c].parameter] = std::move(formula.value);
            } else if (!columns[c].featureId.empty()) {
                const auto included = ReadIncluded(cell);
                if (!included) {
                    return Out::Failure(where + "write yes or no instead of '" + std::string(cell) + "'");
                }
                version.suppressed[columns[c].featureId] = !*included;
            } else if (!columns[c].property.empty()) {
                version.properties[columns[c].property] = cell;
            } else if (!columns[c].component.empty()) {
                version.versions[columns[c].component] = cell;
            }
        }
        table.rows.push_back(std::move(version));
    }
    if (table.rows.empty() || (table.parameters.empty() && table.features.empty() && table.properties.empty() && table.components.empty())) {
        return Out::Failure("The sheet has no configurations. Put parameter names into the first row, and one configuration into each row below");
    }
    return Out::Success(std::move(table));
}

kernel::Result<ConfigurationTable> ReadConfigurationSheet(
    const std::filesystem::path& file, const std::vector<FeatureNode>& features) {
    const auto cells = ReadCells(file, kSheetName);
    return cells ? ConfigurationsFromSheet(cells.value, features)
                 : kernel::Result<ConfigurationTable>::Failure(cells.error);
}

kernel::Result<bool> WriteConfigurationSheet(
    const ConfigurationTable& table, const std::vector<FeatureNode>& features, const std::filesystem::path& file) {
    std::vector<std::vector<std::string>> rows(1);
    rows.front().emplace_back("Configuration");
    rows.front().insert(rows.front().end(), table.parameters.begin(), table.parameters.end());
    const auto nameOf = [&](const std::string& id) {
        const auto f = std::find_if(features.begin(), features.end(), [&](const auto& other) { return other.id == id; });
        return f == features.end() ? id : NameOf(*f);
    };
    for (const auto& id : table.features) {
        rows.front().push_back("Include " + nameOf(id));
    }
    for (const auto& name : table.properties) {
        rows.front().push_back(name == kMaterialColumn ? "Material" : name == kAppearanceColumn ? "Appearance" : "Property " + name);
    }
    for (const auto& id : table.components) {
        rows.front().push_back("Version " + nameOf(id));
    }
    for (const auto& version : table.rows) {
        auto& row = rows.emplace_back();
        row.push_back(version.name);
        for (const auto& name : table.parameters) {
            row.push_back(version.parameters.at(name));
        }
        for (const auto& id : table.features) {
            row.emplace_back(version.suppressed.at(id) ? "no" : "yes");
        }
        for (const auto& name : table.properties) {
            row.push_back(version.properties.at(name));
        }
        for (const auto& id : table.components) {
            row.push_back(version.versions.at(id));
        }
    }
    return WriteCells(rows, file, kSheetName);
}

} // namespace spark3d::document
