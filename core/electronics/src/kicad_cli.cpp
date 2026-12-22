#include "spark3d/electronics/kicad.hpp"

#include "spark3d/process/process_runner.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <string>
#include <system_error>
#include <vector>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr const wchar_t* kProgram = L"kicad-cli.exe";
constexpr wchar_t kPathSeparator = L';';

std::wstring Environment(const wchar_t* name) {
    wchar_t* value = nullptr;
    std::size_t length = 0;
    if (_wdupenv_s(&value, &length, name) != 0 || !value) {
        return {};
    }
    std::wstring out(value);
    std::free(value);
    return out;
}

std::wstring SearchPath() {
    return Environment(L"PATH");
}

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
constexpr char kPathSeparator = ':';

std::string SearchPath() {
    const char* value = std::getenv("PATH");
    return value ? value : "";
}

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

} // namespace

fs::path FindKicadCli() {
    // Installed versions come first: PATH can still hold an old one.
    if (auto installed = InstalledProgram(); !installed.empty()) {
        return installed;
    }
    const auto folders = SearchPath();
    for (std::size_t start = 0; start <= folders.size();) {
        const auto end = std::min(folders.find(kPathSeparator, start), folders.size());
        const fs::path folder = folders.substr(start, end - start);
        std::error_code ec;
        // A relative entry would search the current folder, which can hold a planted program.
        if (folder.is_absolute() && fs::is_regular_file(folder / kProgram, ec)) {
            return folder / kProgram;
        }
        start = end + 1;
    }
    return {};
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
    const int code = process::RunProcess(
        {process::PathToUtf8(cli), "pcb", "export", "step", "--force", "--subst-models",
         "--user-origin=" + Decimal(origin.u) + "x" + Decimal(origin.v) + "mm",
         "--output=" + process::PathToUtf8(output), process::PathToUtf8(input)},
        {timeLimit, {}});
    if (code == process::kTimedOut) {
        return Res::Failure("KiCad did not finish the 3D shape of the board in time");
    }
    // KiCad reports an error when the 3D model of a component is missing, but still writes the rest.
    const auto size = fs::file_size(output, ec);
    if (ec || size == 0) {
        return Res::Failure("KiCad could not make a 3D shape of the board (exit code " + std::to_string(code) + ")");
    }
    return Res::Success(true);
}

} // namespace spark3d::electronics
