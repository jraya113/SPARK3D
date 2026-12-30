#include "spark3d/process/dwg_converter.hpp"

#include "spark3d/process/process_runner.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <system_error>
#include <vector>

namespace spark3d::process {

namespace fs = std::filesystem;

namespace {

/// `name` is the program on PATH, for an empty `program`. `result` has the extension of the output.
std::string Convert(const std::string& name,
                    const fs::path& program,
                    const fs::path& input,
                    const fs::path& source,
                    const fs::path& result,
                    const std::vector<std::string>& options,
                    const fs::path& output,
                    std::chrono::milliseconds timeLimit) {
    std::error_code ec;
    if (!fs::is_regular_file(input, ec)) {
        return "the input file was not found";
    }
    const TemporaryFolder folder("spark3d_dwg_");
    if (folder.Path().empty()) {
        return "no temporary folder could be created";
    }
    fs::copy_file(input, folder.Path() / source, ec);
    if (ec) {
        return "the input file could not be read: " + ec.message();
    }

    // The program starts in the temporary folder, so a relative path to it must be completed first.
    fs::path exe = program.empty() ? fs::path(name) : program;
    if (exe.has_parent_path()) {
        exe = fs::absolute(exe, ec);
    }
    // Relative file names keep the names plain even when the temporary folder's own path is not.
    std::vector<std::string> command{PathToUtf8(exe), PathToUtf8(source)};
    command.insert(command.end(), options.begin(), options.end());
    command.push_back(PathToUtf8(result));
    const int code = RunProcess(command, {timeLimit, folder.Path()});
    if (code == kTimedOut) {
        return name + " did not finish in time, so the file may be damaged";
    }
    if (code != 0 || !fs::exists(folder.Path() / result, ec)) {
        return name + " failed with exit code " + std::to_string(code);
    }
    fs::copy_file(folder.Path() / result, output, fs::copy_options::overwrite_existing, ec);
    return ec ? "the output file could not be written: " + ec.message() : std::string();
}

} // namespace

std::string RunDwg2Dxf(const fs::path& program,
                       const fs::path& input,
                       const fs::path& output,
                       std::chrono::milliseconds timeLimit) {
    // It tells DWG and DXF apart by the extension.
    return Convert("dwg2dxf", program, input, fs::path("input").replace_extension(input.extension()), "output.dxf", {"-y"}, output, timeLimit);
}

std::string RunReadDwg(const fs::path& program,
                       const fs::path& input,
                       const fs::path& output,
                       std::chrono::milliseconds timeLimit) {
    return Convert("spark3d-dwg", program, input, "input.dwg", "output.dxf", {}, output, timeLimit);
}

std::string RunDxf2Dwg(const fs::path& program,
                       const fs::path& input,
                       const fs::path& output,
                       std::chrono::milliseconds timeLimit) {
    return Convert("spark3d-dwg", program, input, "input.dxf", "output.dwg", {}, output, timeLimit);
}

} // namespace spark3d::process
