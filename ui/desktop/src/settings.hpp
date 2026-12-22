#pragma once

#include <QSettings>

namespace spark3d::ui::desktop {

/// What the desktop interface remembers between sessions: the theme, the recent files and options.
inline QSettings Settings() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop"));
}

} // namespace spark3d::ui::desktop
