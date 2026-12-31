#include "colors.hpp"

#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "theme.hpp"

#include <QApplication>
#include <QStyleHints>
#include <QWidget>

namespace spark3d::ui::vault_app {

namespace {

constexpr const char* kDark = "darkTheme"; // The same as in SPARK3D

} // namespace

bool WantsDark() {
    return desktop::Settings().value(QLatin1String(kDark), false).toBool();
}

void RememberDark(bool dark) {
    desktop::Settings().setValue(QLatin1String(kDark), dark);
}

void FitSystemBars([[maybe_unused]] bool dark) {
#ifdef Q_OS_ANDROID
    QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
#endif
}

void ApplyColors(QWidget& window, bool dark) {
    FitSystemBars(dark);
    desktop::SetCurrentTheme(dark);
    icons::SetDesktopIconTheme(dark ? icons::IconTheme::DesktopDark : icons::IconTheme::DesktopLight);
    QApplication::setPalette(desktop::PaletteOf(desktop::CurrentTheme()));
    window.setStyleSheet(desktop::WorkspaceStyle(desktop::CurrentTheme()));
    desktop::RefreshThemedIcons(&window);
}

} // namespace spark3d::ui::vault_app
