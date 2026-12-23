#include "spark3d/drawing/drawing_file.hpp"

#include "spark3d/process/dwg_converter.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <chrono>
#include <system_error>

namespace spark3d::drawing {

kernel::Result<bool> ExportDwg(const SheetGraphics& sheet, const std::filesystem::path& path, const std::filesystem::path& program) {
    using Result = kernel::Result<bool>;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(program, ec)) {
        return Result::Failure("The program that writes DWG files is missing");
    }
    const process::TemporaryFolder folder("spark3d_sheet_");
    if (folder.Path().empty()) {
        return Result::Failure("No temporary folder could be created");
    }
    const auto dxf = folder.Path() / "sheet.dxf";
    if (auto written = ExportDxf(sheet, dxf); !written) {
        return written;
    }
    const std::string error = process::RunDxf2Dwg(program, dxf, path, std::chrono::minutes(1));
    return error.empty() ? Result::Success(true) : Result::Failure("The DWG file could not be written: " + error);
}

} // namespace spark3d::drawing
