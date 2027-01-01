#pragma once

#include "spark3d/document/parameter_sheet.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

[[nodiscard]] std::string ToLower(std::string text);

[[nodiscard]] std::string_view Trimmed(std::string_view text);

/// Nothing when the row ends before this column.
[[nodiscard]] std::string_view CellAt(const std::vector<std::string>& row, std::size_t column);

/// The formula of one cell, in millimeters or degrees. Fails with the reason.
[[nodiscard]] kernel::Result<std::string> FormulaOf(std::string_view value, std::string_view unit, bool decimalComma);

/// The cells of an Excel (.xlsx) or CSV file. Of an Excel file it takes the sheet with this name, or the first one.
[[nodiscard]] kernel::Result<SheetCells> ReadCells(const std::filesystem::path& file, std::string_view preferredSheet);

/// Writes an Excel (.xlsx) or CSV file. Numbers become numbers there, but not in the columns `texts`. It contains nobody's
/// name.
[[nodiscard]] kernel::Result<bool> WriteCells(
    const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file, const std::string& sheet,
    const std::set<std::size_t>& texts = {});

/// The number in twelve digits, without the noise of a conversion such as 76.19999999999999.
[[nodiscard]] std::string NumberText(double value);

/// The number that the whole text is, always with a point. Nothing for a formula.
[[nodiscard]] std::optional<double> ParseNumber(std::string_view text);

} // namespace spark3d::document
