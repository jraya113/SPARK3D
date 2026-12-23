import QtQuick

// The shortest line between two measured items, with its length.
Item {
    id: measure
    readonly property var place: tabletBridge.measureLine
    readonly property real dx: place.x2 - place.x1
    readonly property real dy: place.y2 - place.y1
    readonly property color tint: "#b3267e"

    visible: place.visible

    Rectangle {
        x: measure.place.x1
        y: measure.place.y1 - 1
        width: Math.hypot(measure.dx, measure.dy)
        height: 2
        color: measure.tint
        antialiasing: true
        transform: Rotation { origin.x: 0; origin.y: 1; angle: Math.atan2(measure.dy, measure.dx) * 180 / Math.PI }
    }
    Repeater {
        model: 2
        delegate: Rectangle {
            required property int index
            x: (index === 0 ? measure.place.x1 : measure.place.x2) - 5
            y: (index === 0 ? measure.place.y1 : measure.place.y2) - 5
            width: 10
            height: 10
            radius: 5
            color: measure.tint
            border.color: "#ffffff"
        }
    }
    Rectangle {
        x: (measure.place.x1 + measure.place.x2 - width) / 2
        y: (measure.place.y1 + measure.place.y2 - height) / 2
        width: length.implicitWidth + 20
        height: 28
        radius: 14
        color: "#ffffff"
        border.color: measure.tint
        Text {
            textFormat: Text.PlainText
            id: length
            anchors.centerIn: parent
            text: measure.place.text
            color: measure.tint
            font.pixelSize: 14
            font.weight: Font.DemiBold
        }
    }
}
