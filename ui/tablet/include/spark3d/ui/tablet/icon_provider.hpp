#pragma once

class QQmlEngine;

namespace spark3d::ui::tablet {

class TabletBridge;

/// Lets QML show the command icons:
///     Image { source: "image://spark-icons/tablet-light/extrude"; sourceSize: Qt.size(24, 24) }
/// The first part is a theme name from ui/icons. An unknown icon is an empty image.
void AddIconProvider(QQmlEngine& engine);

/// Lets QML show balls made of the materials for photorealistic pictures, by their place in the
/// bridge's list: "image://spark-materials/3/1". The last part makes QML load a new picture.
void AddMaterialPictures(QQmlEngine& engine, TabletBridge& bridge);

} // namespace spark3d::ui::tablet
