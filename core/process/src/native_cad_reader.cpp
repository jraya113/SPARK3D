#include "spark3d/process/native_cad_reader.hpp"

#include "spark3d/process/process_runner.hpp"

#include <system_error>

namespace spark3d::process {

namespace fs = std::filesystem;

std::string ReadNativeCad(const fs::path& program,
                          const fs::path& input,
                          const fs::path& folder,
                          std::chrono::milliseconds timeLimit,
                          NativeCadFiles& files) {
    files = {};
    std::error_code ec;
    if (!fs::is_regular_file(input, ec)) {
        return "The file was not found";
    }
    // cadmpeg goes by the ending. The rest of the name can hold anything.
    const fs::path source = fs::path("input").replace_extension(input.extension());
    fs::copy_file(input, folder / source, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        return "The file could not be read: " + ec.message();
    }
    // The program starts in `folder`, so a relative path to it must be completed first.
    fs::path exe = program.empty() ? fs::path("cadmpeg") : program;
    if (exe.has_parent_path()) {
        exe = fs::absolute(exe, ec);
    }
    const auto run = [&](const char* command, const char* output) {
        const int code = RunProcess({PathToUtf8(exe), command, "--force", PathToUtf8(source), "-o", output}, {timeLimit, folder});
        return code == 0 && !fs::is_regular_file(folder / output, ec) ? -1 : code;
    };
    constexpr const char* kShape = "shape.step";
    constexpr const char* kHistory = "history.json";
    if (const int code = run("convert", kShape); code != 0) {
        return code == kTimedOut ? "Reading the file took too long, so it may be damaged"
                                 : "cadmpeg could not read the file. Save it as STEP in the program that made it, and open that";
    }
    files.shape = folder / kShape;
    if (run("dump", kHistory) == 0) {
        files.history = folder / kHistory;
    }
    return {};
}

} // namespace spark3d::process
