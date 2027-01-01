#pragma once

// What the files that read and write models share.

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/file_formats.hpp"
#endif

#include <QGuiApplication>
#include <QString>
#include <QStringList>

#include <string_view>

namespace spark3d::ui::desktop::detail {

[[nodiscard]] inline QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

[[nodiscard]] inline QString Text(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

#ifdef SPARK3D_HAS_PRESENTATION
[[nodiscard]] inline QString Patterns(const io::FileFormat& format) {
    QStringList patterns;
    for (const auto ending : format.endings) {
        patterns << QStringLiteral("*.") + Text(ending);
    }
    return patterns.join(QLatin1Char(' '));
}
#endif

/// Shows the wait cursor for as long as it lives.
class WaitCursor {
public:
    WaitCursor() { QGuiApplication::setOverrideCursor(Qt::WaitCursor); }
    ~WaitCursor() { QGuiApplication::restoreOverrideCursor(); }
    WaitCursor(const WaitCursor&) = delete;
    WaitCursor& operator=(const WaitCursor&) = delete;
};

} // namespace spark3d::ui::desktop::detail
