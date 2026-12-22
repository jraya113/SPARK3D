#pragma once

#include <QString>

#include <filesystem>

namespace spark3d::ui::desktop {

/// Keeps non-English file names intact on Windows, which QString::toStdString would not.
[[nodiscard]] inline std::filesystem::path ToPath(const QString& file) {
    return std::filesystem::path(file.toStdU16String());
}

} // namespace spark3d::ui::desktop
