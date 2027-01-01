#pragma once

#include <QString>

#include <filesystem>

class QWidget;

namespace spark3d::ui::desktop {

/// Lets KiCad know the libraries that come with SPARK3D and the ones in the user's folder. Call it before a program of
/// KiCad starts, because the folder can have changed. Gives what the user should know, or nothing.
[[nodiscard]] QString ListKicadLibraries(const std::filesystem::path& cli);

/// Asks for the folder and lists its libraries. Gives the result in words, or nothing when the user cancels.
[[nodiscard]] QString RunKicadLibraryPanel(QWidget* parent, const std::filesystem::path& cli);

} // namespace spark3d::ui::desktop
