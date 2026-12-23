#pragma once

#include "spark3d/document/parameter_table.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// A spreadsheet that lists parameters: one row each, with a name, a value and an optional unit.
// Zero Qt dependencies.
namespace spark3d::document {

/// The texts of a sheet, row by row. Rows can have different lengths.
struct SheetCells {
    std::vector<std::vector<std::string>> rows;
    bool decimalComma = false; // "12,5" is a number, as in files from countries that write it so
};

/// Reads the text of a CSV file. Fields are separated by commas, semicolons or tabs.
[[nodiscard]] kernel::Result<SheetCells> ReadCsv(std::string_view text);

/// The parameters in the order of the sheet. Lengths come out in millimeters and angles in degrees.
/// A first row such as "Name, Value, Unit" says which column is which. Rows without a name are
/// skipped, and so are rows that start with "#".
[[nodiscard]] kernel::Result<std::vector<ParameterInput>> ParametersFromSheet(const SheetCells& cells);

/// The parameters of `wanted` that are new or have another formula than in `current`, with the
/// names spelled as in `current`.
[[nodiscard]] std::vector<ParameterInput> ChangedParameters(
    const std::vector<GlobalParameter>& current, std::vector<ParameterInput> wanted);

/// False on systems whose build has no reader for Excel files.
[[nodiscard]] bool CanUseExcelFiles() noexcept;

/// Reads an Excel (.xlsx) or CSV file. Of an Excel file it takes the sheet "Parameters", or the first one.
[[nodiscard]] kernel::Result<std::vector<ParameterInput>> ReadParameterSheet(const std::filesystem::path& file);

/// The points of a sheet in millimeters: X in the first column and Y in the second, or where a
/// heading says. The unit can stand in the first cell.
[[nodiscard]] kernel::Result<std::vector<kernel::Vec2>> PointsFromSheet(const SheetCells& cells);
/// Reads the points of an Excel (.xlsx) or CSV file. Of an Excel file it takes the sheet "Points", or the first one.
[[nodiscard]] kernel::Result<std::vector<kernel::Vec2>> ReadPointSheet(const std::filesystem::path& file);

/// Writes an Excel (.xlsx) or CSV file that ReadParameterSheet reads back. It contains nobody's name.
[[nodiscard]] kernel::Result<bool> WriteParameterSheet(
    const std::vector<GlobalParameter>& parameters, const std::filesystem::path& file);

} // namespace spark3d::document
