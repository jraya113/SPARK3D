#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/package/safe_file.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::document {

[[nodiscard]] kernel::Result<std::string> ReadBytes(const std::filesystem::path& path);

/// A failure never damages an existing file, see package::WriteSafely. `what` names the
/// file in a message, such as "document".
[[nodiscard]] kernel::Result<bool> WriteBytes(const std::filesystem::path& path, std::string_view bytes, const std::string& what,
                                              package::Backup backup = package::Backup::None);

/// The way a file is named inside of another one in `folder`: from there, so that both can move together.
[[nodiscard]] std::string NameFrom(const std::filesystem::path& folder, const std::string& file);

} // namespace spark3d::document
