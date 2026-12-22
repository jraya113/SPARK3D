import QtQuick

// Shows how the model is turned. Tap a side to look at it, drag to orbit, double-tap to reset.
Canvas {
    id: cube
    width: 92
    height: 92
    antialiasing: true

    readonly property var axes: tabletBridge.viewAxes
    readonly property var sides: [
        { view: "front", label: qsTr("Front"), n: [0, -1, 0], u: [1, 0, 0], v: [0, 0, 1] },
        { view: "back", label: qsTr("Back"), n: [0, 1, 0], u: [-1, 0, 0], v: [0, 0, 1] },
        { view: "right", label: qsTr("Right"), n: [1, 0, 0], u: [0, 1, 0], v: [0, 0, 1] },
        { view: "left", label: qsTr("Left"), n: [-1, 0, 0], u: [0, -1, 0], v: [0, 0, 1] },
        { view: "top", label: qsTr("Top"), n: [0, 0, 1], u: [1, 0, 0], v: [0, 1, 0] },
        { view: "bottom", label: qsTr("Bottom"), n: [0, 0, -1], u: [1, 0, 0], v: [0, -1, 0] }
    ]
    onAxesChanged: requestPaint()

    function along(vector, first) {
        return vector[0] * axes[first] + vector[1] * axes[first + 1] + vector[2] * axes[first + 2]
    }
    function place(side, u, v) {
        const p = [0, 1, 2].map(function(i) { return side.n[i] + u * side.u[i] + v * side.v[i] })
        const size = width * 0.27
        return Qt.point(width / 2 + size * along(p, 0), height / 2 - size * along(p, 3))
    }
    function corners(side) {
        return [place(side, -1, -1), place(side, 1, -1), place(side, 1, 1), place(side, -1, 1)]
    }
    function facing(side) { return -along(side.n, 6) }

    function sideAt(x, y) {
        for (const side of sides) {
            if (facing(side) <= 0.05) {
                continue
            }
            const c = corners(side)
            let inside = true
            for (let i = 0; i < 4; ++i) {
                const a = c[i]
                const b = c[(i + 1) % 4]
                inside = inside && (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x) <= 0
            }
            if (inside) {
                return side
            }
        }
        return null
    }

    onPaint: {
        const g = getContext("2d")
        g.reset()
        if (axes.length < 9) {
            return
        }
        g.lineWidth = 1.2
        g.lineJoin = "round"
        g.textAlign = "center"
        g.textBaseline = "middle"
        for (const side of sides) {
            const toward = facing(side)
            if (toward <= 0.01) {
                continue
            }
            const c = corners(side)
            g.beginPath()
            g.moveTo(c[0].x, c[0].y)
            for (let i = 1; i < 4; ++i) {
                g.lineTo(c[i].x, c[i].y)
            }
            g.closePath()
            const shade = Math.round(225 + 28 * toward)
            g.fillStyle = Qt.rgba(shade / 255, shade / 255, Math.min(1, (shade + 4) / 255), 1)
            g.fill()
            g.strokeStyle = "#aab4c0"
            g.stroke()
            // The label lies on its side of the cube.
            const middle = place(side, 0, 0)
            g.save()
            g.transform(along(side.u, 0), -along(side.u, 3), -along(side.v, 0), along(side.v, 3), middle.x, middle.y)
            g.fillStyle = "#1c2430"
            g.font = "15px sans-serif"
            g.fillText(side.label, 0, 0)
            g.restore()
        }
    }

    MouseArea {
        anchors.fill: parent
        property point last
        property bool moved: false
        onPressed: function(mouse) {
            last = Qt.point(mouse.x, mouse.y)
            moved = false
        }
        onPositionChanged: function(mouse) {
            if (moved || Math.abs(mouse.x - last.x) + Math.abs(mouse.y - last.y) > 8) {
                tabletBridge.orbit(2 * (mouse.x - last.x), 2 * (mouse.y - last.y))
                last = Qt.point(mouse.x, mouse.y)
                moved = true
            }
        }
        onClicked: function(mouse) {
            const side = moved ? null : cube.sideAt(mouse.x, mouse.y)
            if (side) {
                tabletBridge.setView(side.view)
            }
        }
        onDoubleClicked: tabletBridge.setView("home")
    }
}
