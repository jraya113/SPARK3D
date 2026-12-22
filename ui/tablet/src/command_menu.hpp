#pragma once

#include <QVariantList>
#include <QVariantMap>

#include <string>
#include <vector>

namespace spark3d::ui::shell {
struct HostCommand;
}

namespace spark3d::ui::tablet {

/// One entry of a menu, in the form the QML interface reads.
[[nodiscard]] QVariantMap MenuEntry(const QString& id, const QString& label, const QString& icon);

/// The groups of a tablet menu. Desktop commands that no other menu names are in "More", so a new
/// desktop command is on the tablet from the start.
[[nodiscard]] QVariantList MenuGroups(const QString& menu, const std::vector<shell::HostCommand>& desktop);

/// Every entry of every menu.
[[nodiscard]] QVariantList AllMenuEntries(const std::vector<shell::HostCommand>& desktop);

} // namespace spark3d::ui::tablet
