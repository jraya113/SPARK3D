#pragma once

#include <QString>

class QWidget;

/// On Linux, the program can run out of one file, an AppImage, that nobody installs. The file is opened as a folder in
/// a new place at each start, so everything that outlives the program has to name the file and not that folder.
namespace spark3d::ui::desktop {

/// The AppImage that this program runs from, or nothing
[[nodiscard]] QString OwnAppImage();

/// The same for given surroundings. Programs inherit them from each other, so they count only when `programFolder` is
/// inside `appFolder`.
[[nodiscard]] QString AppImageOf(const QString& appImage, const QString& appFolder, const QString& programFolder);

/// The file that starts this program: its AppImage, or the program itself
[[nodiscard]] QString ProgramFile();

/// The program that a menu entry (.desktop) starts, or nothing
[[nodiscard]] QString ProgramOfMenuEntry(const QString& entryFile);

/// The text of a menu entry that starts `program` instead. The entry disappears by itself when the file is deleted.
[[nodiscard]] QString MenuEntryFor(const QString& entry, const QString& program);

/// Copies the menu entry, the icon and the file types out of `share` into `dataFolder`, usually ~/.local/share.
/// `package` is the name of the entry, such as spark3d. False when a file could not be written.
[[nodiscard]] bool AddToMenu(const QString& package, const QString& appImage, const QString& share, const QString& dataFolder);

/// Asks once whether an AppImage should be in the menu and open its files with a double-click. Afterwards keeps the
/// entry right when the file has moved or a newer one was started. Does nothing in an installed program.
void OfferMenuEntry(QWidget* parent);

} // namespace spark3d::ui::desktop
