#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::package {

enum class Backup { None,
                    Keep }; // The file that is replaced stays beside the new one, as "<name>.bak"

/// Writes a whole file so that a failure, a crash or a power cut leaves either the old file or the new one, never a
/// part of one. The bytes go into another file of the same folder and onto the disk before that file takes the name.
/// Gives what went wrong, or nothing. A file that is no whole package never replaces an older backup.
[[nodiscard]] std::string WriteSafely(const std::filesystem::path& file, std::string_view bytes, Backup backup = Backup::None);

/// Part of the name of such a file while it is written. One can stay behind after a crash.
inline constexpr std::string_view kUnfinishedMark = ".sparktmp.";

} // namespace spark3d::package
