#pragma once

#include "spark3d/electronics/device.hpp"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

struct KicadBoard {
    Device device;
    /// The middle of the board outline on the KiCad sheet, where Y points down.
    kernel::Vec2 origin{};
    /// The files with the 3D models of the components, with the board's own text variables filled in.
    std::vector<std::string> models;
};

/// Reads the components, pins and outline of a KiCad board, version 5 or newer.
[[nodiscard]] kernel::Result<KicadBoard> ParseKicadBoard(std::string_view text);
/// Also refuses a board with 3D models on another computer than its own, because KiCad would sign in there.
[[nodiscard]] kernel::Result<KicadBoard> ReadKicadBoard(const std::filesystem::path& path);

/// KiCad's command line program: the one that comes with SPARK3D, otherwise the newest that the user installed, or
/// the one on PATH. On Linux, the one that comes with SPARK3D is an AppImage with all programs of KiCad in it. Empty
/// when there is no KiCad.
[[nodiscard]] std::filesystem::path FindKicadCli();

/// Lets KiCad 7 or newer write the board and the 3D models of its components as a STEP file with
/// `origin` as its zero point. An empty program path uses FindKicadCli.
[[nodiscard]] kernel::Result<bool> ExportKicadBoardToStep(
    const std::filesystem::path& program,
    const std::filesystem::path& board,
    const kernel::Vec2& origin,
    const std::filesystem::path& step,
    std::chrono::milliseconds timeLimit = std::chrono::minutes(10));

} // namespace spark3d::electronics
