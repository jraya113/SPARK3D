#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace spark3d::process {

/// Converts a DWG or DXF file to DXF with libdxfrw's `dwg2dxf` program. An empty program path
/// looks for `dwg2dxf` on PATH. Returns an error message, or an empty string on success.
///
/// The program cannot open names outside the Windows code page and can run forever on a damaged
/// file. So it works on a copy with a plain name in a folder of its own, and is stopped at the
/// time limit. The output file is only written when the conversion succeeded.
[[nodiscard]] std::string RunDwg2Dxf(const std::filesystem::path& program,
                                     const std::filesystem::path& input,
                                     const std::filesystem::path& output,
                                     std::chrono::milliseconds timeLimit);

/// Reads the lines and curves of a DWG file into a DXF file with the program `spark3d-dwg`, in the same way.
[[nodiscard]] std::string RunReadDwg(const std::filesystem::path& program,
                                     const std::filesystem::path& input,
                                     const std::filesystem::path& output,
                                     std::chrono::milliseconds timeLimit);

/// Converts a DXF file that SPARK3D wrote to DWG with the program `spark3d-dwg`, in the same way.
[[nodiscard]] std::string RunDxf2Dwg(const std::filesystem::path& program,
                                     const std::filesystem::path& input,
                                     const std::filesystem::path& output,
                                     std::chrono::milliseconds timeLimit);

} // namespace spark3d::process
