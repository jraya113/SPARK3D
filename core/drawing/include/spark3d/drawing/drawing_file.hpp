#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::drawing {

/// Writes a drawing as JSON text, which the document keeps.
[[nodiscard]] std::string Serialize(const Drawing& drawing);
/// Fails on text that is no drawing, on a newer version and on incomplete content.
[[nodiscard]] kernel::Result<Drawing> Parse(std::string_view text);

/// One sign alone, as JSON text, for annotations outside of a drawing.
[[nodiscard]] std::string SerializeSign(const Sign& sign);
[[nodiscard]] kernel::Result<Sign> ParseSign(std::string_view text);

/// Writes one sheet as an AutoCAD R12 DXF file in millimetres. Lines, circles, arcs and texts stay
/// what they are. Dimensions become lines and texts.
[[nodiscard]] kernel::Result<bool> ExportDxf(const SheetGraphics& sheet, const std::filesystem::path& path);

/// Writes one sheet as a DWG file of AutoCAD 2000, with the same content as the DXF file. `program`
/// is `spark3d-dwg`, which runs on its own.
[[nodiscard]] kernel::Result<bool> ExportDwg(const SheetGraphics& sheet, const std::filesystem::path& path, const std::filesystem::path& program);

} // namespace spark3d::drawing
