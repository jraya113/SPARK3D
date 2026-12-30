#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::document {

/// Writes rows of texts as an Excel (.xlsx) or CSV file. What reads as a number is one in the file. `sheet` is the name
/// of the sheet in Excel. Some devices can only write CSV, and then it fails with that message.
[[nodiscard]] kernel::Result<bool> WriteTable(const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file, const std::string& sheet);

} // namespace spark3d::document
