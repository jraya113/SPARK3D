import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Spark3D.Viewport 1.0

// Android / touch-native Shapr3D-style workspace backed directly by QQuickVTKItem
// (one-finger orbit, pinch-to-zoom, two-finger pan, tap to select).
// Focuses on 3D/2D design & Presentation viewing; CAE analysis is offloaded remotely via
// /services/cloud (Docker Linux solver worker).
Item {
    id: root
    anchors.fill: parent

    SparkQuickVtkViewport {
        id: vtkViewport
        anchors.fill: parent

        // Selects the face or edge under a tap. Drags and pinches go on to the camera.
        TapHandler {
            onTapped: function(eventPoint) {
                vtkViewport.pickAt(eventPoint.position.x, eventPoint.position.y)
            }
        }

        PinchHandler {
            id: pinch
            target: null
            onScaleChanged: function(delta) {
                vtkViewport.zoomAt(pinch.centroid.position.x, pinch.centroid.position.y, delta)
            }
            onTranslationChanged: function(delta) {
                vtkViewport.panBy(delta.x, delta.y)
            }
        }
    }

    // Minimal floating Shapr3D-style pill bar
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
                text: "Iso"
                onClicked: vtkViewport.resetIsometricCamera()
            }
            ToolButton {
                text: "Remote CAE"
                onClicked: tabletBridge.requestRemoteCaeInfo()
            }
        }
    }

    // Context-sensitive floating action menu (Face / Edge selection)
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
            Button {
                visible: tabletBridge.selectionKind === "face"
                text: "Push +5mm"
                onClicked: tabletBridge.pushPullSelected(5.0)
            }
            Button {
                visible: tabletBridge.selectionKind === "face"
                text: "Pull -3mm"
                onClicked: tabletBridge.pushPullSelected(-3.0)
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
            Button {
                text: "Clear"
                onClicked: tabletBridge.clearSelection()
            }
        }
    }

    // Toast feedback banner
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
