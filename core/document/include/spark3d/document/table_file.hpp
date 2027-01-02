#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstddef>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace spark3d::document {

/// Writes rows of texts as an Excel (.xlsx) or CSV file. What reads as a number is one in the file. `sheet` is the name
/// of the sheet in Excel. Some devices can only write CSV, and then it fails with that message. The columns `texts` never
/// become numbers, because Excel would make 12 of the part number 0012.
[[nodiscard]] kernel::Result<bool> WriteTable(const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file, const std::string& sheet,
                                              const std::set<std::size_t>& texts = {});
[[nodiscard]] bool CanWriteExcel();
/// The cells of an Excel (.xlsx) or CSV file as texts. Of an Excel file it takes the sheet with this name, or the first one.
[[nodiscard]] kernel::Result<std::vector<std::vector<std::string>>> ReadTable(const std::filesystem::path& file, const std::string& sheet);

} // namespace spark3d::document
