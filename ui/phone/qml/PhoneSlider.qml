import QtQuick
import "qrc:/spark3d/ui/tablet/qml"

// A slider that a finger can hold.
Item {
    id: slider
    property real low: 0
    property real high: 1
    property real value: 0
    property string name: ""
    readonly property real share: high > low ? Math.min(1, Math.max(0, (value - low) / (high - low))) : 0
    signal moved(real to)
    signal released()
    implicitHeight: Theme.touch
    Accessible.role: Accessible.Slider
    Accessible.name: name

    Rectangle {
        x: knob.width / 2
        width: parent.width - knob.width
        height: 4
        radius: 2
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.line
        Rectangle {
            width: parent.width * slider.share
            height: parent.height
            radius: 2
            color: Theme.accent
        }
    }
    Rectangle {
        id: knob
        x: (parent.width - width) * slider.share
        anchors.verticalCenter: parent.verticalCenter
        width: 26
        height: 26
        radius: 13
        color: "#ffffff"
        border.color: Theme.accent
        border.width: area.pressed ? 4 : 2
    }
    MouseArea {
        id: area
        anchors.fill: parent
        preventStealing: true
        function follow(x) {
            const share = Math.min(1, Math.max(0, (x - knob.width / 2) / (width - knob.width)))
            slider.moved(slider.low + share * (slider.high - slider.low))
        }
        onPressed: function(mouse) { follow(mouse.x) }
        onPositionChanged: function(mouse) { follow(mouse.x) }
        onReleased: slider.released()
    }
}
