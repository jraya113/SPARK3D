#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::electronics {

/// The windows of KiCad that SPARK3D opens. The project window has buttons for all the others, and only from there do
/// the schematic and the board exchange their changes.
enum class KicadWindow {
    Project,
    Schematic, // Alone, for a file without a project
    Board,     // Alone, for a file without a project
    FootprintEditor, // The project window, because only that one loads the libraries for it
    GerberViewer,
    ImageConverter,
    Calculator,
    SheetEditor,
};

/// The program and its arguments that open a window of KiCad, in UTF-8. `cli` is what FindKicadCli found. A `file`
/// opens in the window: a .kicad_pro in the project window.
[[nodiscard]] std::vector<std::string> KicadWindowCommand(const std::filesystem::path& cli, KicadWindow window,
                                                          const std::filesystem::path& file = {});

/// A quick command that only succeeds when KiCad can start. An AppImage needs a part of Linux that can be missing.
/// Empty when there is nothing to check.
[[nodiscard]] std::vector<std::string> KicadCheckCommand(const std::filesystem::path& cli);

} // namespace spark3d::electronics
