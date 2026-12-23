#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::document {

[[nodiscard]] kernel::Result<std::string> ReadBytes(const std::filesystem::path& path);

/// Writes to a temporary file first, so that a failure never damages an existing file. `what` names the
/// file in a message, such as "document".
[[nodiscard]] kernel::Result<bool> WriteBytes(const std::filesystem::path& path, std::string_view bytes, const std::string& what);

/// The way a file is named inside of another one in `folder`: from there, so that both can move together.
[[nodiscard]] std::string NameFrom(const std::filesystem::path& folder, const std::string& file);

} // namespace spark3d::document
