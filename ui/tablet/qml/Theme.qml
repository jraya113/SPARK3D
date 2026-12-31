pragma Singleton
import QtQuick

// Colors and sizes of the touch interface. Only the app Spark Vault can be dark so far: SPARK3D's own pages have more colors.
QtObject {
    property bool dark: false
    readonly property color page: dark ? "#222933" : "#f4f6f9" // Behind everything
    readonly property color field: dark ? "#2e3642" : "#ffffff"
    readonly property color panel: dark ? "#fc3b4453" : "#fcffffff"
    readonly property color line: dark ? "#556070" : "#d9dee5"
    readonly property color ink: dark ? "#f0f2f5" : "#1c2430"
    readonly property color quiet: dark ? "#a9b2be" : "#6b7684"
    readonly property color accent: dark ? "#38abdf" : "#1f6fe5"
    readonly property color accentText: dark ? "#101a24" : "#ffffff"
    readonly property color accentSoft: dark ? "#335f86" : "#e3edfd"
    readonly property color pressed: dark ? "#4c5a6e" : "#eef1f5"
    readonly property color problem: dark ? "#ff9b8f" : "#b3261e"
    readonly property color note: dark ? "#4c5a6e" : "#1c2430" // A message over the page, with white text
    readonly property int touch: 46 // The smallest size that a finger hits reliably
    readonly property int gap: 12
    readonly property int radius: 12
}
