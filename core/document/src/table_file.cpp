#include "spark3d/document/table_file.hpp"

#include "parameter_sheet_text.hpp"

namespace spark3d::document {

kernel::Result<bool> WriteTable(const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file, const std::string& sheet,
                                const std::set<std::size_t>& texts) {
    return WriteCells(rows, file, sheet, texts);
}

bool CanWriteExcel() {
#ifdef SPARK3D_HAS_EXCEL
    return true;
#else
    return false;
#endif
}

} // namespace spark3d::document
