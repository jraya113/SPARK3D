#include "spark3d/electronics/kicad_windows.hpp"

#include "kicad_program.hpp"

#include "spark3d/process/process_runner.hpp"

namespace spark3d::electronics {

namespace {

/// What KiCad calls the window. Two have no name: the project window opens by itself, and the image converter is a
/// program of its own.
const char* FrameOf(KicadWindow window) {
    switch (window) {
    case KicadWindow::Project:
    case KicadWindow::ImageConverter: return "";
    case KicadWindow::Schematic: return "sch";
    case KicadWindow::Board: return "pcb";
    case KicadWindow::FootprintEditor: return "fpedit";
    case KicadWindow::GerberViewer: return "gerb";
    case KicadWindow::Calculator: return "calc";
    case KicadWindow::SheetEditor: return "ds";
    }
    return "";
}

} // namespace

std::vector<std::string> KicadWindowCommand(const std::filesystem::path& cli, KicadWindow window, const std::filesystem::path& file) {
    if (cli.empty()) {
        return {};
    }
    const std::string program = window == KicadWindow::ImageConverter ? "bitmap2component" : "kicad";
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
