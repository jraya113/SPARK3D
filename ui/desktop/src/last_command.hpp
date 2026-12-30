#pragma once

#include <QString>

#include <memory>
#include <string>

class QKeyEvent;
class QWidget;

namespace spark3d::ui::desktop {

class CommandCatalog;

/// Whether "Repeat" in the right-click menu and Enter in the 3D view offer this command afterwards. Those that
/// only change the view, save or undo are not what someone wants to go on with.
[[nodiscard]] bool IsWorthRepeating(const std::string& id);

/// True when this key runs `last` again: Enter, unless the command takes something away.
[[nodiscard]] bool RepeatsWith(const QKeyEvent& key, const QString& last);

/// Puts the name of each button of a ribbon tab that is pressed from now on into `last`. Only those that are not
/// in the command registry, because the workspace notes the others when it runs them. `last` must outlive `tab`.
void RememberButtonsOf(QWidget& tab, const std::shared_ptr<const CommandCatalog>& catalog, QString& last);

} // namespace spark3d::ui::desktop
