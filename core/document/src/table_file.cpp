#include "spark3d/document/table_file.hpp"

#include "parameter_sheet_text.hpp"

namespace spark3d::document {

kernel::Result<bool> WriteTable(const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file, const std::string& sheet) {
    return WriteCells(rows, file, sheet);
}

} // namespace spark3d::document
