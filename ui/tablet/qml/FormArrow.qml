import QtQuick

// An arrow on the model that belongs to a value in the open panel of a command. The panel shows the value.
Item {
    id: handle
    required property int index
    readonly property var place: formArrows.list[index] || ({ visible: false, x: 0, y: 0, angle: 0, name: "" })
    // Those along the axes have the colors of the axes.
    readonly property color tint: ({ x: "#d33f3f", y: "#2f9a44", z: "#1f6fe5" })[place.name] || "#e8740c"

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
            for (const pass of [{ color: "#ffffff", width: 9 }, { color: String(handle.tint), width: 5 }]) {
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
        Connections {
            target: handle
            function onTintChanged() { arrow.requestPaint() }
        }
        MouseArea {
            anchors.fill: parent
            anchors.leftMargin: 4 // Room for another tap on the point itself
            anchors.topMargin: -6
            anchors.bottomMargin: -6
            anchors.rightMargin: -10
            preventStealing: true
            Accessible.role: Accessible.Slider
            Accessible.name: handle.place.name
            onPressed: function(mouse) {
                const at = mapToItem(handle.parent, mouse.x, mouse.y)
                formArrows.press(handle.index, at.x, at.y)
            }
            onPositionChanged: function(mouse) {
                const at = mapToItem(handle.parent, mouse.x, mouse.y)
                formArrows.move(at.x, at.y)
            }
            onReleased: formArrows.release()
            onCanceled: formArrows.release()
        }
    }
}
