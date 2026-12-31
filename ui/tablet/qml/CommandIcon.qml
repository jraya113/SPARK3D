import QtQuick

// A command icon by its name in ui/icons.
Image {
    property string name: ""
    width: 24
    height: 24
    sourceSize: Qt.size(24, 24)
    source: name.length > 0 ? "image://spark-icons/" + (Theme.dark ? "tablet-dark/" : "tablet-light/") + name : ""
}
