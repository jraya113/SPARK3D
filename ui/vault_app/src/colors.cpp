#include "colors.hpp"

#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "theme.hpp"

#include <QApplication>
#include <QColor>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif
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

void FitSystemBars([[maybe_unused]] bool dark, [[maybe_unused]] const QColor& behind) {
#ifdef Q_OS_ANDROID
    QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light); // The signs in the bars
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("org/spark3d/vault/VaultActivity", "colorBars", "(Landroid/content/Context;I)V", activity.object(),
                                       static_cast<jint>(behind.rgb()));
#endif
}

void ApplyColors(QWidget& window, bool dark) {
    desktop::SetCurrentTheme(dark);
    FitSystemBars(dark, desktop::CurrentTheme().tabRow);
    icons::SetDesktopIconTheme(dark ? icons::IconTheme::DesktopDark : icons::IconTheme::DesktopLight);
    QApplication::setPalette(desktop::PaletteOf(desktop::CurrentTheme()));
    window.setStyleSheet(desktop::WorkspaceStyle(desktop::CurrentTheme()));
    desktop::RefreshThemedIcons(&window);
}

} // namespace spark3d::ui::vault_app
