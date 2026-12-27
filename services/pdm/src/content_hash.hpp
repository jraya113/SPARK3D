#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace spark3d::services::pdm {

/// The SHA-256 of a file, which names its contents in the vault. Nothing when the file cannot be read.
[[nodiscard]] std::optional<std::string> TryHashOf(const std::filesystem::path& path);

} // namespace spark3d::services::pdm
