import QtQuick

// The drag arrow on the model with its value. Tap the value to type it.
Item {
    id: handle
    readonly property var place: tabletBridge.handle
    readonly property real turn: place.angle * Math.PI / 180
    signal typeValue()

    visible: place.visible
    x: place.x
    y: place.y

    Canvas {
        id: arrow
        width: 64
        height: 40
        x: 8
        y: -height / 2
        transform: Rotation { origin.x: -arrow.x; origin.y: arrow.height / 2; angle: handle.place.angle }
        onPaint: {
            const g = getContext("2d")
            g.reset()
            g.lineCap = "round"
            g.lineJoin = "round"
            for (const pass of [{ color: "#ffffff", width: 9 }, { color: "#1f6fe5", width: 5 }]) {
                g.strokeStyle = pass.color
                g.lineWidth = pass.width
                g.beginPath()
                g.moveTo(8, 20)
                g.lineTo(54, 20)
                g.moveTo(42, 9)
                g.lineTo(54, 20)
                g.lineTo(42, 31)
                g.stroke()
            }
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -10
            preventStealing: true
            onPressed: function(mouse) {
                const at = mapToItem(handle.parent, mouse.x, mouse.y)
                tabletBridge.handlePress(at.x, at.y)
            }
            onPositionChanged: function(mouse) {
                const at = mapToItem(handle.parent, mouse.x, mouse.y)
                tabletBridge.handleMove(at.x, at.y)
            }
        }
    }

    Rectangle {
        x: 104 * Math.cos(handle.turn) - width / 2
        y: 92 * Math.sin(handle.turn) - height / 2
        width: Math.max(64, value.implicitWidth + 24)
        height: 36
        radius: 18
        color: "#ffffff"
        border.color: Theme.accent
        border.width: 1.5
        Text {
            id: value
            anchors.centerIn: parent
            text: tabletBridge.editText
            color: Theme.accent
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -5
            onClicked: handle.typeValue()
        }
    }
}
