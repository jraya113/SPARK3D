import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    anchors.fill: parent

    // Full-bleed transparent overlay sitting directly over the shared ViewportWidget.
    // All touch/stylus gestures (tap, drag orbit, pinch zoom) are forwarded through the bridge.
    Item {
        id: gestureSurface
        anchors.fill: parent

        TapHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchScreen | PointerDevice.Stylus
            onTapped: function(eventPoint) {
                tabletBridge.handleTap(
                    Math.round(eventPoint.position.x),
                    Math.round(eventPoint.position.y))
            }
        }

        DragHandler {
            id: orbitDrag
            acceptedDevices: PointerDevice.TouchScreen | PointerDevice.Stylus | PointerDevice.Mouse
            property point lastPos: Qt.point(0, 0)
            onActiveChanged: {
                if (active) {
                    lastPos = centroid.position
                }
            }
            onCentroidChanged: {
                if (active) {
                    const dx = centroid.position.x - lastPos.x
                    const dy = centroid.position.y - lastPos.y
                    lastPos = centroid.position
                    tabletBridge.handleOrbitDrag(dx, dy)
                }
            }
        }

        PinchHandler {
            id: pinchZoom
            target: null
            property real lastScale: 1.0
            onActiveChanged: {
                if (active) {
                    lastScale = 1.0
                }
            }
            onActiveScaleChanged: {
                if (active && lastScale > 0.0) {
                    const ratio = activeScale / lastScale
                    lastScale = activeScale
                    tabletBridge.handlePinchZoom(ratio)
                }
            }
        }
    }

    // Top-left minimal floating pill: Undo / Redo / Fit (Shapr3D aesthetic)
    Rectangle {
        id: quickPill
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: 18
        height: 44
        width: quickRow.implicitWidth + 24
        radius: 22
        color: "#eeffffff"
        border.color: "#ccd6e2"
        border.width: 1

        RowLayout {
            id: quickRow
            anchors.centerIn: parent
            spacing: 8

            ToolButton {
                text: "Undo"
                onClicked: tabletBridge.undo()
            }
            ToolButton {
                text: "Redo"
                onClicked: tabletBridge.redo()
            }
            Rectangle {
                width: 1
                height: 20
                color: "#d0dae6"
            }
            ToolButton {
                text: "Fit"
                onClicked: tabletBridge.fitAll()
            }
            ToolButton {
                text: "Iso"
                onClicked: tabletBridge.viewIsometric()
            }
        }
    }

    // Bottom-center context-sensitive floating action menu (appears on Face / Edge selection)
    Rectangle {
        id: contextMenu
        visible: tabletBridge.selectionKind !== "none"
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 28
        height: 56
        width: contextRow.implicitWidth + 32
        radius: 28
        color: "#f2182230"
        border.color: "#3d82f6"
        border.width: 1.5

        RowLayout {
            id: contextRow
            anchors.centerIn: parent
            spacing: 10

            Label {
                text: tabletBridge.selectionLabel
                color: "#cbd5e1"
                font.pixelSize: 12
                font.bold: true
            }

            Rectangle {
                width: 1
                height: 22
                color: "#475569"
            }

            // Face-specific actions
            Button {
                visible: tabletBridge.selectionKind === "face"
                text: "Sketch"
                onClicked: tabletBridge.sketchOnFace()
            }
            Button {
                visible: tabletBridge.selectionKind === "face"
                text: "Push +5mm"
                onClicked: tabletBridge.pushPullSelected(5.0)
            }
            Button {
                visible: tabletBridge.selectionKind === "face"
                text: "Offset +2mm"
                onClicked: tabletBridge.offsetSelectedFace(2.0)
            }
            Button {
                visible: tabletBridge.selectionKind === "face"
                text: "Delete/Heal"
                onClicked: tabletBridge.deleteHealSelectedFace()
            }
            Button {
                visible: tabletBridge.selectionKind === "face" || tabletBridge.selectionKind === "edge"
                text: "Align"
                onClicked: tabletBridge.alignSelected()
            }

            // Edge-specific actions
            Button {
                visible: tabletBridge.selectionKind === "edge"
                text: "Project"
                onClicked: tabletBridge.projectSelected()
            }
            Button {
                visible: tabletBridge.selectionKind === "edge"
                text: "Fillet 2mm"
                onClicked: tabletBridge.filletSelected(2.0)
            }
            Button {
                visible: tabletBridge.selectionKind === "edge"
                text: "Chamfer 2mm"
                onClicked: tabletBridge.chamferSelected(2.0)
            }

            // Quick touch/stylus dimension entry
            SpinBox {
                id: quickDimSpin
                visible: tabletBridge.selectionKind !== "none"
                from: 1
                to: 100
                value: 5
                editable: true
            }
            Button {
                visible: tabletBridge.selectionKind !== "none"
                text: "Apply mm"
                onClicked: tabletBridge.applyQuickDimension(quickDimSpin.value)
            }

            Button {
                text: "Clear"
                onClicked: tabletBridge.clearSelection()
            }
        }
    }

    // Floating smart-snap / auto-constraint & DOF badge (top-right)
    Rectangle {
        visible: tabletBridge.activeInference.length > 0 || tabletBridge.dofStatus !== "—"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 18
        height: 36
        width: snapRow.implicitWidth + 24
        radius: 18
        color: "#e61e293b"
        border.color: "#3d82f6"
        border.width: 1

        RowLayout {
            id: snapRow
            anchors.centerIn: parent
            spacing: 8

            Label {
                visible: tabletBridge.activeInference.length > 0
                text: "Snap: " + tabletBridge.activeInference
                color: "#60a5fa"
                font.pixelSize: 12
                font.bold: true
            }
            Label {
                visible: tabletBridge.dofStatus !== "—"
                text: "DOF: " + tabletBridge.dofStatus
                color: "#f8fafc"
                font.pixelSize: 12
            }
        }
    }

    // Subtle toast message for feedback / auto-rollback error messages
    Rectangle {
        visible: tabletBridge.toastMessage.length > 0
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: 18
        height: 36
        width: toastText.implicitWidth + 28
        radius: 18
        color: "#e61e293b"

        Label {
            id: toastText
            anchors.centerIn: parent
            text: tabletBridge.toastMessage
            color: "#f8fafc"
            font.pixelSize: 12
        }
    }
}
