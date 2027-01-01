#include "spark3d/electronics/kicad_windows.hpp"

#include "kicad_program.hpp"

#include "spark3d/process/process_runner.hpp"

namespace spark3d::electronics {

namespace {

/// The program that opens the window. Started with "--frame", the window of the schematic, the board or the footprints
/// has no libraries: only these programs load them.
const char* ProgramOf(KicadWindow window) {
    switch (window) {
    case KicadWindow::Schematic: return "eeschema";
    case KicadWindow::Board: return "pcbnew";
    case KicadWindow::ImageConverter: return "bitmap2component";
    default: return "kicad";
    }
}

/// What the program "kicad" calls the window, or nothing for its own one and for the other programs
const char* FrameOf(KicadWindow window) {
    switch (window) {
    case KicadWindow::GerberViewer: return "gerb";
    case KicadWindow::Calculator: return "calc";
    case KicadWindow::SheetEditor: return "ds";
    default: return "";
    }
}

} // namespace

std::vector<std::string> KicadWindowCommand(const std::filesystem::path& cli, KicadWindow window, const std::filesystem::path& file) {
    if (cli.empty()) {
        return {};
    }
    const std::string program = ProgramOf(window);
    std::vector<std::string> command;
    if (IsAppImage(cli)) {
        command = {process::PathToUtf8(cli), program};
    } else {
        command = {process::PathToUtf8(cli.parent_path() / (program + process::PathToUtf8(cli.extension())))};
    }
    if (const std::string frame = FrameOf(window); !frame.empty()) {
        command.push_back("--frame=" + frame);
    }
    if (!file.empty()) {
        command.push_back(process::PathToUtf8(file));
    }
    return command;
}

std::vector<std::string> KicadCheckCommand(const std::filesystem::path& cli) {
    return IsAppImage(cli) ? std::vector<std::string>{process::PathToUtf8(cli), "kicad-cli", "version"} : std::vector<std::string>{};
}

} // namespace spark3d::electronics
