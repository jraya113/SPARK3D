#pragma once

#include <filesystem>

namespace spark3d::process {

/// The folder of the running program. Empty when the system does not tell it.
[[nodiscard]] std::filesystem::path ProgramFolder();

/// SPARK3D_TOOLCHAINS_DIR, or toolchains/ next to the running program: the programs that come with SPARK3D. Empty
/// when there is none. The current folder is not searched: it can be a downloaded project that holds a planted program.
[[nodiscard]] std::filesystem::path ToolchainsFolder();

} // namespace spark3d::process
