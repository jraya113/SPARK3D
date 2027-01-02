#pragma once

class QColor;
class QWidget;

namespace spark3d::ui::desktop {
enum class ThemeName;
}

namespace spark3d::ui::vault_app {

/// Light or dark, as chosen last, for tablets and phones. Blueprint is only for computers, and counts as dark here.
[[nodiscard]] bool WantsDark();
void RememberDark(bool dark);

/// Android's own signs at the edges of the screen, such as the clock, in a color that is readable there, and what
/// lies behind them. Does nothing on a computer.
void FitSystemBars(bool dark, const QColor& behind);

/// Colors a window made of widgets, and those that open over it.
void ApplyColors(QWidget& window, desktop::ThemeName name);

} // namespace spark3d::ui::vault_app
