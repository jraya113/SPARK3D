#pragma once

#include <QIcon>
#include <QImage>
#include <QString>
#include <QStringList>

namespace spark3d::ui::icons {

/// Every theme shows the same drawings in other colors. The desktop themes shade the solids, and
/// the tablet themes are quiet line drawings with one accent color.
enum class IconTheme { DesktopLight,
                       DesktopDark,
                       DesktopBlueprint,
                       TabletLight,
                       TabletDark };

/// Names of all drawings, sorted. Does not include the other names that FindIcon accepts.
[[nodiscard]] QStringList IconNames();

/// The drawing that `name` stands for, or an empty string if there is none.
[[nodiscard]] QString FindIcon(const QString& name);

/// The colors that drawings may use, as the SVG files write them. Themes replace them.
[[nodiscard]] QStringList ThemeColors();

/// "desktop-light", "desktop-dark", "desktop-blueprint", "tablet-light" or "tablet-dark". Anything else is DesktopLight.
[[nodiscard]] IconTheme ThemeFromName(const QString& name);

/// Draws an icon `pixels` device pixels wide and high. Null if there is no such icon.
[[nodiscard]] QImage RenderIcon(const QString& name, IconTheme theme, int pixels);

/// An icon that is drawn sharply at every size and display scale. Null if there is no such icon.
[[nodiscard]] QIcon MakeIcon(const QString& name, IconTheme theme);

/// The name SPARK3D in gold letters on royal blue, `height` device pixels high. The same in every theme.
[[nodiscard]] QImage RenderLogo(int height);

/// The icon of the program: the 3 of sparks inside the D of the logo. Sharp at every size.
[[nodiscard]] QIcon AppIcon();

/// The icon of Spark Vault, the program of its own: the door of a safe with sparks on its wheel.
[[nodiscard]] QIcon VaultIcon();

/// For a program of another repository: AppIcon and RenderLogo then show its pictures. `icon` is a file without its ending,
/// such as ":/spark_build/icon", beside which there is one with "-small" for small sizes. `logo` has its ending.
void UseProgramPictures(const QString& icon, const QString& logo);

/// The theme of desktop icons made from now on. Icons that exist already keep their colors.
void SetDesktopIconTheme(IconTheme theme);
[[nodiscard]] IconTheme DesktopIconTheme();

} // namespace spark3d::ui::icons
