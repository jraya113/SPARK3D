#pragma once

class QWidget;

namespace spark3d::ui::vault_app {

/// Light or dark, as chosen last. On a computer, SPARK3D keeps its choice in the same place.
[[nodiscard]] bool WantsDark();
void RememberDark(bool dark);

/// Android's own signs at the edges of the screen, such as the clock, in a color that is readable there. Nothing on a computer.
void FitSystemBars(bool dark);

/// Colors a window made of widgets, and those that open over it.
void ApplyColors(QWidget& window, bool dark);

} // namespace spark3d::ui::vault_app
