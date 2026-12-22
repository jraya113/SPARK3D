#pragma once

#include "spark3d/document/parameter_sheet.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// A number, or a text that is written as it is.
struct ExcelCell {
    std::string text;
    bool isNumber = false;
    double number = 0.0;
};

/// Takes the sheet `preferredSheet`, in any case, or the first one.
[[nodiscard]] kernel::Result<SheetCells> ReadExcel(const std::filesystem::path& file, std::string_view preferredSheet);
[[nodiscard]] kernel::Result<bool> WriteExcel(const std::vector<std::vector<ExcelCell>>& rows,
                                              const std::filesystem::path& file, const std::string& sheet);

} // namespace spark3d::document
