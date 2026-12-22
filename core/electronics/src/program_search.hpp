#pragma once

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

namespace spark3d::electronics {

#ifdef _WIN32
using ProgramText = std::wstring;

/// The value of an environment variable, or nothing.
inline ProgramText Environment(const wchar_t* name) {
    wchar_t* value = nullptr;
    std::size_t length = 0;
    if (_wdupenv_s(&value, &length, name) != 0 || !value) {
        return {};
    }
    ProgramText out(value);
    std::free(value);
    return out;
}
#else
using ProgramText = std::string;

/// The value of an environment variable, or nothing.
inline ProgramText Environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}
#endif

/// Searches the folders of PATH for a program.
inline std::filesystem::path FindOnPath(const ProgramText& program) {
#ifdef _WIN32
    const auto folders = Environment(L"PATH");
    constexpr wchar_t kSeparator = L';';
#else
    const auto folders = Environment("PATH");
    constexpr char kSeparator = ':';
#endif
    for (std::size_t start = 0; start <= folders.size();) {
        const auto end = std::min(folders.find(kSeparator, start), folders.size());
        const std::filesystem::path folder = folders.substr(start, end - start);
        std::error_code ec;
        // A relative entry would search the current folder, which can hold a planted program.
        if (folder.is_absolute() && std::filesystem::is_regular_file(folder / program, ec)) {
            return folder / program;
        }
        start = end + 1;
    }
    return {};
}

} // namespace spark3d::electronics
