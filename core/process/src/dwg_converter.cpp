#include "spark3d/process/dwg_converter.hpp"

#include "spark3d/process/process_runner.hpp"

#include <random>
#include <system_error>

namespace spark3d::process {

namespace fs = std::filesystem;

namespace {

/// A new, empty folder that is deleted with everything in it.
class TemporaryFolder {
public:
    TemporaryFolder() {
        std::error_code ec;
        const fs::path root = fs::temp_directory_path(ec);
        std::random_device random;
        for (int attempt = 0; !ec && attempt < 100; ++attempt) {
            const fs::path candidate = root / ("spark3d_dwg_" + std::to_string(random()));
            if (fs::create_directory(candidate, ec)) {
                path_ = candidate;
                return;
            }
        }
    }
    ~TemporaryFolder() {
        if (!path_.empty()) {
            std::error_code ec;
            fs::remove_all(path_, ec);
        }
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    /// Empty when the folder could not be created.
    [[nodiscard]] const fs::path& Path() const { return path_; }

private:
    fs::path path_;
};

} // namespace

std::string RunDwg2Dxf(const fs::path& program,
                       const fs::path& input,
                       const fs::path& output,
                       std::chrono::milliseconds timeLimit) {
    std::error_code ec;
    if (!fs::is_regular_file(input, ec)) {
        return "the input file was not found";
    }
    const TemporaryFolder folder;
    if (folder.Path().empty()) {
        return "no temporary folder could be created";
    }
    // dwg2dxf tells DWG and DXF apart by the extension.
    const fs::path source = fs::path("input").replace_extension(input.extension());
    const fs::path result = "output.dxf";
    fs::copy_file(input, folder.Path() / source, ec);
    if (ec) {
        return "the input file could not be read: " + ec.message();
    }

    // The program starts in the temporary folder, so a relative path to it must be completed first.
    fs::path exe = program.empty() ? fs::path("dwg2dxf") : program;
    if (exe.has_parent_path()) {
        exe = fs::absolute(exe, ec);
    }
    // Relative file names keep the names plain even when the temporary folder's own path is not.
    const int code = RunProcess({PathToUtf8(exe), PathToUtf8(source), "-y", PathToUtf8(result)},
                                {timeLimit, folder.Path()});
    if (code == kTimedOut) {
        return "dwg2dxf did not finish in time, so the file may be damaged";
    }
    if (code != 0 || !fs::exists(folder.Path() / result, ec)) {
        return "dwg2dxf failed with exit code " + std::to_string(code);
    }
    fs::copy_file(folder.Path() / result, output, fs::copy_options::overwrite_existing, ec);
    return ec ? "the output file could not be written: " + ec.message() : std::string();
}

} // namespace spark3d::process
