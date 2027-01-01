#pragma once

#include <filesystem>

namespace spark3d::electronics {

/// An AppImage has all programs of KiCad in it. The first argument says which one runs.
[[nodiscard]] bool IsAppImage(const std::filesystem::path& program);

} // namespace spark3d::electronics
