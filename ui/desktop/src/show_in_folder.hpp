#pragma once

#include <QString>

namespace spark3d::ui::desktop {

/// Opens the folder of a file in the file manager of the computer, on Windows with the file selected.
/// It never starts the file itself. False when the folder cannot be opened.
bool ShowInFolder(const QString& file);

} // namespace spark3d::ui::desktop
