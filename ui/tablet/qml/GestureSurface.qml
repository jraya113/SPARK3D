import QtQuick

// Turns touches, pen strokes and mouse input on the 3D view, the sketch or the drawing into bridge calls.
//   Fingers: one orbits, or moves a selected part of an assembly, two pan and zoom, three swipe to undo (left) or redo (right).
//   In a sketch the pen draws. Without a pen, one finger draws.
//   On a photorealistic picture the fingers move its camera.
//   In a drawing one finger or the pen moves the item under it, or else the sheet.
Item {
    id: surface
    property bool penSeen: false
    readonly property bool sketching: tabletBridge.sketch.open
    readonly property bool onPage: sketching || tabletBridge.sheet.open
    // A finger that went down on a menu or a panel above this surface stays theirs, so that it can scroll them.
    readonly property int notFromItems: PointerHandler.CanTakeOverFromHandlersOfDifferentType | PointerHandler.ApprovesTakeOverByAnything
    signal touched()

    onWidthChanged: tabletBridge.setViewSize(width, height)
    onHeightChanged: tabletBridge.setViewSize(width, height)

    // A pen or a mouse hits what it points at. A finger needs more room.
    function tapped(point, count, fine) {
        touched()
        tabletBridge.tapWhenLifted(point.x, point.y, count === 2, fine)
    }

    // One finger, pen or mouse button that moves
    component Stroke: DragHandler {
        id: stroke
        property string action: "orbit" // "orbit", "pan" or "draw"
        property bool fine: true
        property string current: ""
        property point last
        target: null
        grabPermissions: surface.notFromItems
        minimumPointCount: 1
        maximumPointCount: 1

        function finish() {
            if (current === "draw") {
                if (secondFinger.active) {
                    tabletBridge.drawCancel(last.x, last.y)
                } else {
                    tabletBridge.drawEnd(last.x, last.y)
                }
            } else if (current === "orbit") {
                tabletBridge.drop()
            }
            current = ""
        }
        onActiveChanged: {
            if (active) {
                surface.touched()
                tabletBridge.pointWith(fine)
                current = action
                last = centroid.position
                if (current === "draw") {
                    tabletBridge.drawStart(centroid.pressPosition.x, centroid.pressPosition.y)
                } else if (current === "orbit") {
                    tabletBridge.grab(centroid.pressPosition.x, centroid.pressPosition.y)
                }
            } else {
                // Wait until every handler knows whether another finger came down.
                Qt.callLater(finish)
            }
        }
        onCentroidChanged: {
            if (!active) {
                return
            }
            const now = centroid.position
            if (current === "orbit") {
                tabletBridge.dragTo(now.x, now.y, now.x - last.x, now.y - last.y)
            } else if (current === "pan") {
                tabletBridge.pan(now.x - last.x, now.y - last.y)
            } else {
                tabletBridge.drawMove(now.x, now.y)
            }
            last = now
        }
    }

    TapHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onTapped: function(point) { surface.tapped(point.position, tapCount, true) }
    }
    TapHandler {
        acceptedDevices: PointerDevice.TouchScreen
        onTapped: function(point) {
            // A resting hand must not draw while the pen is in use.
            if (!surface.sketching || !surface.penSeen || tabletBridge.sketch.tool === "sketch.select") {
                surface.tapped(point.position, tapCount, false)
            }
        }
    }
    TapHandler {
        acceptedDevices: PointerDevice.Stylus | PointerDevice.Airbrush
        onTapped: function(point) {
            surface.penSeen = true
            surface.tapped(point.position, tapCount, true)
        }
    }

    Stroke {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        action: surface.onPage ? "draw" : "orbit"
    }
    Stroke {
        acceptedDevices: PointerDevice.Mouse
        acceptedButtons: Qt.MiddleButton | Qt.RightButton
        action: "pan"
    }
    Stroke {
        acceptedDevices: PointerDevice.Stylus | PointerDevice.Airbrush
        action: surface.onPage ? "draw" : "orbit"
        onActiveChanged: surface.penSeen = true
    }
    Stroke {
        acceptedDevices: PointerDevice.TouchScreen
        fine: false
        action: surface.onPage && !(surface.sketching && surface.penSeen) ? "draw" : "orbit"
    }

    // Each of these follows one finger, so the second is active only while two are down.
    PointHandler { acceptedDevices: PointerDevice.TouchScreen }
    PointHandler { id: secondFinger; acceptedDevices: PointerDevice.TouchScreen }

    PinchHandler {
        id: pinch
        target: null
        grabPermissions: surface.notFromItems
        minimumPointCount: 2
        maximumPointCount: 2
        onActiveChanged: if (active) surface.touched()
        onScaleChanged: function(delta) {
            tabletBridge.zoom(centroid.position.x, centroid.position.y, delta)
        }
        onTranslationChanged: function(delta) { tabletBridge.pan(delta.x, delta.y) }
    }
    PinchHandler {
        id: swipe
        property real distance: 0
        readonly property real enough: 60
        target: null
        grabPermissions: surface.notFromItems
        minimumPointCount: 3
        maximumPointCount: 3
        onTranslationChanged: function(delta) { distance += delta.x }
        onActiveChanged: {
            if (!active) {
                if (distance <= -enough) {
                    tabletBridge.undo()
                } else if (distance >= enough) {
                    tabletBridge.redo()
                }
            }
            distance = 0
        }
    }
    WheelHandler {
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: function(event) {
            tabletBridge.zoom(event.x, event.y, Math.pow(1.0015, event.angleDelta.y))
        }
    }
}
