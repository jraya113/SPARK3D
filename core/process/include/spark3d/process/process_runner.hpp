#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::process {

/// Converts a path to UTF-8. On Windows, path.string() uses the ANSI code page instead,
/// which loses or rejects characters outside it.
[[nodiscard]] std::string PathToUtf8(const std::filesystem::path& path);

/// Quotes one argument so that a Windows program reads it back unchanged.
[[nodiscard]] std::string QuoteWindowsArgument(std::string_view arg);

/// Joins UTF-8 arguments into one UTF-8 Windows command line.
[[nodiscard]] std::string BuildWindowsCommandLine(const std::vector<std::string>& argv);

#ifdef _WIN32
/// Converts UTF-8 to the UTF-16 that Windows wide-character functions expect.
[[nodiscard]] std::wstring Utf8ToWide(std::string_view text);
#endif

/// Returned by RunProcess when the program was stopped at the time limit.
inline constexpr int kTimedOut = -2;

struct RunOptions {
    std::chrono::milliseconds timeLimit{0}; ///< The program is stopped after this long. 0 means no limit.
    std::filesystem::path workingDirectory; ///< Empty keeps the current folder.
    /// Names and values in UTF-8 that the program gets on top of the variables of this one.
    std::vector<std::pair<std::string, std::string>> variables{};
};

/// Runs a program without a shell and waits for it. Arguments are UTF-8; argv[0] is the
/// program, which is looked up on PATH when it has no folder. Returns its exit code, or
/// -1 when it could not be started (on POSIX systems, 127 when it was not found).
/// With a working directory, argv[0] must be a bare name or an absolute path.
[[nodiscard]] int RunProcess(const std::vector<std::string>& argv, const RunOptions& options = {});

} // namespace spark3d::process
