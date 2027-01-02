#include "spark3d/document/table_file.hpp"

#include "parameter_sheet_text.hpp"

#include <utility>

namespace spark3d::document {

kernel::Result<bool> WriteTable(const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file, const std::string& sheet,
                                const std::set<std::size_t>& texts) {
    return WriteCells(rows, file, sheet, texts);
}

kernel::Result<std::vector<std::vector<std::string>>> ReadTable(const std::filesystem::path& file, const std::string& sheet) {
    using Out = kernel::Result<std::vector<std::vector<std::string>>>;
    auto cells = ReadCells(file, sheet);
    return cells ? Out::Success(std::move(cells.value.rows)) : Out::Failure(cells.error);
}

bool CanWriteExcel() {
#ifdef SPARK3D_HAS_EXCEL
    return true;
#else
    return false;
#endif
}

} // namespace spark3d::document
