pragma Singleton
import QtQuick

// Colors and sizes of the touch interface.
QtObject {
    readonly property color panel: "#fcffffff"
    readonly property color line: "#d9dee5"
    readonly property color ink: "#1c2430"
    readonly property color quiet: "#6b7684"
    readonly property color accent: "#1f6fe5"
    readonly property color accentSoft: "#e3edfd"
    readonly property color pressed: "#eef1f5"
    readonly property int touch: 46 // The smallest size that a finger hits reliably
    readonly property int gap: 12
    readonly property int radius: 12
}
