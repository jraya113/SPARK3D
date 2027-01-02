#include "colors.hpp"

#include "ribbon_builder.hpp"
#include "theme.hpp"

#include <QColor>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif
#include <QGuiApplication>
#include <QStyleHints>
#include <QWidget>

namespace spark3d::ui::vault_app {

bool WantsDark() {
    return desktop::RememberedTheme() != desktop::ThemeName::Light;
}

void RememberDark(bool dark) {
    desktop::RememberTheme(dark ? desktop::ThemeName::Dark : desktop::ThemeName::Light);
}

void FitSystemBars([[maybe_unused]] bool dark, [[maybe_unused]] const QColor& behind) {
#ifdef Q_OS_ANDROID
    QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light); // The signs in the bars
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("org/spark3d/vault/VaultActivity", "colorBars", "(Landroid/content/Context;I)V", activity.object(),
                                       static_cast<jint>(behind.rgb()));
#endif
}

void ApplyColors(QWidget& window, desktop::ThemeName name) {
    desktop::UseTheme(name);
    FitSystemBars(desktop::CurrentTheme().dark, desktop::CurrentTheme().tabRow);
    window.setStyleSheet(desktop::WorkspaceStyle(desktop::CurrentTheme()));
    desktop::RefreshThemedIcons(&window);
}

} // namespace spark3d::ui::vault_app
