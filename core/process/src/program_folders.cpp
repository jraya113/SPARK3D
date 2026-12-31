#include "spark3d/process/program_folders.hpp"

#include "spark3d/process/program_search.hpp"

#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace spark3d::process {

std::filesystem::path ProgramFolder() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    buffer.resize(length);
    return std::filesystem::path(buffer).parent_path();
#else
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

std::filesystem::path ToolchainsFolder() {
#ifdef _WIN32
    const std::filesystem::path chosen = Environment(L"SPARK3D_TOOLCHAINS_DIR");
#else
    const std::filesystem::path chosen = Environment("SPARK3D_TOOLCHAINS_DIR");
#endif
    std::error_code ec;
    if (!chosen.empty() && std::filesystem::exists(chosen, ec)) {
        return chosen;
    }
    const auto candidate = ProgramFolder() / "toolchains";
    return std::filesystem::is_directory(candidate, ec) ? candidate : std::filesystem::path{};
}

} // namespace spark3d::process
