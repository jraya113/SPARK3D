#pragma once

class QQmlEngine;

namespace spark3d::ui::tablet {

/// Lets QML show the command icons:
///     Image { source: "image://spark-icons/tablet-light/extrude"; sourceSize: Qt.size(24, 24) }
/// The first part is a theme name from ui/icons. An unknown icon is an empty image.
void AddIconProvider(QQmlEngine& engine);

} // namespace spark3d::ui::tablet
