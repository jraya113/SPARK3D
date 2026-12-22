#pragma once

#include "spark3d/document/parameter_sheet.hpp"

namespace spark3d::document {

/// A number, or a text that is written as it is.
struct ExcelCell {
    std::string text;
    bool isNumber = false;
    double number = 0.0;
};

[[nodiscard]] kernel::Result<SheetCells> ReadExcel(const std::filesystem::path& file);
[[nodiscard]] kernel::Result<bool> WriteExcel(const std::vector<std::vector<ExcelCell>>& rows,
                                              const std::filesystem::path& file);

} // namespace spark3d::document
