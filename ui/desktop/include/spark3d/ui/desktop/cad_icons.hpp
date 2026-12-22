#pragma once

#include "spark3d/ui/icons/icon_library.hpp"

namespace spark3d::ui::desktop {

/// A desktop icon in the current theme. It is sharp at every size, so the size is only a hint of
/// where the icon is used. See ui/icons for the names.
inline QIcon MakeCadIcon(const QString& name, [[maybe_unused]] int size = 32) {
    return icons::MakeIcon(name, icons::DesktopIconTheme());
}

} // namespace spark3d::ui::desktop
