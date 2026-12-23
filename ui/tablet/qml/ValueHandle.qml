import QtQuick

// Something on the model that can be dragged, with its value. Tap it or the value to type one.
Item {
    id: handle
    required property int index
    readonly property var place: tabletBridge.handles[index] || nothing
    readonly property var nothing: ({ visible: false, kind: "arrow", x: 0, y: 0, angle: 0, name: "",
                                      value: 0, unit: "", text: "", labeled: false })
    readonly property real turn: place.angle * Math.PI / 180
    // Handles for all three axes have the colors of the axes: X red, Y green and Z blue.
    readonly property color tint: place.kind === "section" ? "#c8641b"
                                : tabletBridge.handleCount < 6 ? "#1f6fe5" : ["#d33f3f", "#2f9a44", "#1f6fe5"][index % 3]
    property real leftEdge: 0 // What is left of here is covered by panels
    signal typeValue()

    // The handle can appear right under the finger. Then a second tap still means the model.
    function tapped() {
        if (!tabletBridge.secondTap(grip.from.x, grip.from.y)) handle.typeValue()
    }

    visible: place.visible
    x: place.x
    y: place.y

    Canvas {
        id: arrow
        readonly property bool turns: handle.place.kind === "turn"
        readonly property color tint: handle.tint
        width: 64
        height: 40
        x: turns ? -width / 2 : 8
        y: -height / 2
        transform: Rotation { origin.x: -arrow.x; origin.y: arrow.height / 2; angle: handle.place.angle }
        onTurnsChanged: requestPaint()
        onTintChanged: requestPaint()
        onPaint: {
            const g = getContext("2d")
            g.reset()
            g.lineCap = "round"
            g.lineJoin = "round"
            for (const pass of [{ color: "#ffffff", width: 9 }, { color: String(tint), width: 5 }]) {
                g.strokeStyle = pass.color
                g.lineWidth = pass.width
                g.beginPath()
                if (turns) {
                    // A bow with a point at both ends
                    g.moveTo(14, 25)
                    g.quadraticCurveTo(32, 11, 50, 25)
                    g.moveTo(15, 14)
                    g.lineTo(13, 26)
                    g.lineTo(25, 28)
                    g.moveTo(49, 14)
                    g.lineTo(51, 26)
                    g.lineTo(39, 28)
                } else {
                    g.moveTo(8, 20)
                    g.lineTo(54, 20)
                    g.moveTo(42, 9)
                    g.lineTo(54, 20)
                    g.lineTo(42, 31)
                }
                g.stroke()
            }
        }
        MouseArea {
            id: grip
            property point from
            property bool dragged: false
            anchors.fill: parent
            anchors.margins: tabletBridge.handleCount < 6 ? -10 : -4
            preventStealing: true
            Accessible.role: Accessible.Slider
            Accessible.name: handle.place.name
            onPressed: function(mouse) {
                from = mapToItem(handle.parent, mouse.x, mouse.y)
                dragged = false
                tabletBridge.handlePress(handle.index, from.x, from.y)
            }
            onPositionChanged: function(mouse) {
                const at = mapToItem(handle.parent, mouse.x, mouse.y)
                if (dragged || Math.hypot(at.x - from.x, at.y - from.y) > 5) {
                    dragged = true
                    tabletBridge.handleMove(at.x, at.y)
                }
            }
            onReleased: if (!dragged) handle.tapped()
        }
    }

    Rectangle {
        visible: handle.place.labeled
        readonly property real beyondTip: (arrow.turns ? 70 : 104) * Math.cos(handle.turn) - width / 2
        readonly property bool covered: handle.x + beyondTip < handle.leftEdge
        x: Math.max(handle.leftEdge - handle.x, covered ? -52 * Math.cos(handle.turn) - width / 2 : beyondTip)
        y: (covered ? -36 : arrow.turns ? 50 : 92) * Math.sin(handle.turn) - height / 2
        width: Math.max(64, value.implicitWidth + 24)
        height: 36
        radius: 18
        color: "#ffffff"
        border.color: handle.tint
        border.width: 1.5
        Text {
            textFormat: Text.PlainText
            id: value
            anchors.centerIn: parent
            text: handle.place.text
            color: handle.tint
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -5
            // Not onClicked, which leaves out the second of two quick taps
            onPressed: function(mouse) { grip.from = mapToItem(handle.parent, mouse.x, mouse.y) }
            onReleased: if (containsMouse) handle.tapped()
        }
    }
}
