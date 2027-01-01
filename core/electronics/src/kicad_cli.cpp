#include "spark3d/electronics/kicad.hpp"
#include "spark3d/electronics/kicad_libraries.hpp"
#include "spark3d/electronics/kicad_windows.hpp"

#include "kicad_program.hpp"
#include "program_search.hpp"

#include "spark3d/process/process_runner.hpp"
#include "spark3d/process/program_folders.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr const wchar_t* kProgram = L"kicad-cli.exe";

/// "10.0" becomes {10, 0}, so that it comes after "9.0".
std::vector<int> VersionOf(const fs::path& folder) {
    const std::string text = process::PathToUtf8(folder.filename());
    std::vector<int> out;
    const char* at = text.data();
    const char* const end = at + text.size();
    while (at < end) {
        int number = 0;
        const auto [next, error] = std::from_chars(at, end, number);
        if (error != std::errc()) {
            break;
        }
        out.push_back(number);
        at = next < end ? next + 1 : end;
    }
    return out;
}

fs::path InstalledProgram() {
    fs::path best;
    std::vector<int> bestVersion;
    for (const auto& root : {Environment(L"ProgramFiles"), Environment(L"LOCALAPPDATA")}) {
        if (root.empty()) {
            continue;
        }
        for (const auto& folder : {fs::path(root) / L"KiCad", fs::path(root) / L"Programs" / L"KiCad"}) {
            std::error_code ec;
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                const fs::path program = it->path() / L"bin" / kProgram;
                std::error_code missing;
                const auto version = VersionOf(it->path());
                if (fs::is_regular_file(program, missing) && (best.empty() || version > bestVersion)) {
                    best = program;
                    bestVersion = version;
                }
            }
        }
    }
    return best;
}
#else
constexpr const char* kProgram = "kicad-cli";

fs::path InstalledProgram() {
    const fs::path mac = "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli";
    std::error_code ec;
    return fs::is_regular_file(mac, ec) ? mac : fs::path();
}
#endif

/// The shortest form with a dot, whatever the language of the computer.
std::string Decimal(double value) {
    std::array<char, 64> buffer{};
    const auto [end, error] =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed, 6);
    return error == std::errc() ? std::string(buffer.data(), end) : std::string("0");
}

/// The program in one folder of KiCad
fs::path ProgramIn(const fs::path& folder) {
    std::error_code ec;
    if (const auto program = folder / "bin" / kProgram; fs::is_regular_file(program, ec)) {
        return program;
    }
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unreadable;
        if (IsAppImage(it->path()) && it->is_regular_file(unreadable)) {
            return it->path();
        }
    }
    return {};
}

/// The KiCad that comes with SPARK3D. In the folder of a developer it lies one folder deeper, named after its version.
fs::path OwnProgram() {
    const auto toolchains = process::ToolchainsFolder();
    if (toolchains.empty()) {
        return {};
    }
    const auto folder = toolchains / "kicad";
    if (auto program = ProgramIn(folder); !program.empty()) {
        return program;
    }
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unreadable;
        if (it->is_directory(unreadable)) {
            if (auto program = ProgramIn(it->path()); !program.empty()) {
                return program;
            }
        }
    }
    return {};
}

} // namespace

bool IsAppImage(const fs::path& program) {
    return program.extension() == ".AppImage";
}

fs::path FindKicadCli() {
    if (auto own = OwnProgram(); !own.empty()) {
        return own;
    }
    // Installed versions come first: PATH can still hold an old one.
    if (auto installed = InstalledProgram(); !installed.empty()) {
        return installed;
    }
    return FindOnPath(kProgram);
}

kernel::Result<bool> ExportKicadBoardToStep(
    const fs::path& program,
    const fs::path& board,
    const kernel::Vec2& origin,
    const fs::path& step,
    std::chrono::milliseconds timeLimit) {
    using Res = kernel::Result<bool>;
    const fs::path cli = program.empty() ? FindKicadCli() : program;
    if (cli.empty()) {
        return Res::Failure("Opening a KiCad board needs KiCad 7 or newer. Install it from www.kicad.org");
    }
    std::error_code ec;
    const fs::path input = fs::absolute(board, ec);
    const fs::path output = ec ? fs::path() : fs::absolute(step, ec);
    if (ec) {
        return Res::Failure("The KiCad board could not be read");
    }
    fs::remove(output, ec);
    std::vector<std::string> command{process::PathToUtf8(cli)};
    if (IsAppImage(cli)) {
        command.emplace_back("kicad-cli");
    }
    for (auto argument : {std::string("pcb"), std::string("export"), std::string("step"), std::string("--force"), std::string("--subst-models"),
                          "--user-origin=" + Decimal(origin.u) + "x" + Decimal(origin.v) + "mm", "--output=" + process::PathToUtf8(output),
                          process::PathToUtf8(input)}) {
        command.push_back(std::move(argument));
    }
    const int code = process::RunProcess(command, {timeLimit, {}, KicadLibraryVariables()});
    if (code == process::kTimedOut) {
        return Res::Failure("KiCad did not finish the 3D shape of the board in time");
    }
    // KiCad reports an error when the 3D model of a component is missing, but still writes the rest.
    const auto size = fs::file_size(output, ec);
    if (ec || size == 0) {
        if (const auto check = KicadCheckCommand(cli); !check.empty() && process::RunProcess(check, {timeLimit, {}}) != 0) {
            return Res::Failure("KiCad cannot start on this computer. Install the package fuse3 with your Linux system's package manager");
        }
        return Res::Failure("KiCad could not make a 3D shape of the board (exit code " + std::to_string(code) + ")");
    }
    return Res::Success(true);
}

} // namespace spark3d::electronics
