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
            Rectangle {
                width: 1
                height: 20
                color: "#d0dae6"
            }
            ToolButton {
                id: vizToggle
                text: "Visualize"
                checkable: true
            }
        }
    }

    // Shapr3D-style frosted-glass left vertical Tool Rail
    Rectangle {
        id: leftToolRail
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 16
        width: 64
        height: railCol.implicitHeight + 20
        radius: 20
        color: "#edffffff"
        border.color: "#cbd5e1"
        border.width: 1

        ColumnLayout {
            id: railCol
            anchors.centerIn: parent
            spacing: 8

            Repeater {
                model: [
                    { glyph: "✎", label: "Sketch", action: "sketch" },
                    { glyph: "＋", label: "Add", action: "add" },
                    { glyph: "◈", label: "Tools", action: "tools" },
                    { glyph: "◉", label: "Visuals", action: "viz" }
                ]
                delegate: Rectangle {
                    width: 48
                    height: 48
                    radius: 14
                    color: railArea.containsMouse ? "#dbeafe" : "transparent"
                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 1
                        Label {
                            text: modelData.glyph
                            font.pixelSize: 16
                            color: "#0f172a"
                            Layout.alignment: Qt.AlignHCenter
                        }
                        Label {
                            text: modelData.label
                            font.pixelSize: 9
                            font.bold: true
                            color: "#334155"
                            Layout.alignment: Qt.AlignHCenter
                        }
                    }
                    MouseArea {
                        id: railArea
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            if (modelData.action === "sketch") tabletBridge.sketchOnFace()
                            else if (modelData.action === "viz") vizToggle.checked = !vizToggle.checked
                            else if (modelData.action === "tools") keypadPopup.open()
                            else if (modelData.action === "add") addMenu.open()
                        }
                    }
                }
            }
        }
    }

    // Shapes offered by the "Add" button of the tool rail
    Menu {
        id: addMenu
        x: leftToolRail.x + leftToolRail.width + 10
        y: leftToolRail.y
        MenuItem { text: "Box"; onTriggered: tabletBridge.addPrimitive("box") }
        MenuItem { text: "Cylinder"; onTriggered: tabletBridge.addPrimitive("cylinder") }
        MenuItem { text: "Sphere"; onTriggered: tabletBridge.addPrimitive("sphere") }
    }

    // One-tap Visualization Mode swatch & lighting preset drawer (v0.6.0)
    Rectangle {
        visible: vizToggle.checked
        anchors.top: quickPill.bottom
        anchors.left: parent.left
        anchors.topMargin: 10
        anchors.leftMargin: 18
        height: 44
        width: vizRow.implicitWidth + 24
        radius: 22
        color: "#ee1e293b"
        border.color: "#60a5fa"
        border.width: 1

        RowLayout {
            id: vizRow
            anchors.centerIn: parent
            spacing: 8

            Label { text: "Mat:"; color: "#94a3b8"; font.pixelSize: 11 }
            Repeater {
                model: [
                    { id: "anodized_aluminum", color: "#b8c4d6", op: 1.0 },
                    { id: "powder_coated_steel", color: "#334155", op: 1.0 },
                    { id: "brushed_stainless", color: "#d4d8dd", op: 1.0 },
                    { id: "polycarbonate", color: "#dbeafe", op: 0.72 },
                    { id: "glass", color: "#e0f2fe", op: 0.45 }
                ]
                delegate: Rectangle {
                    width: 20; height: 20; radius: 10
                    color: modelData.color
                    opacity: modelData.op
                    border.color: "#ffffff"; border.width: 1.5
                    MouseArea {
                        anchors.fill: parent
                        onClicked: tabletBridge.applyAppearance(modelData.id)
                    }
                }
            }
            Rectangle { width: 1; height: 18; color: "#475569" }
            Label { text: "Light:"; color: "#94a3b8"; font.pixelSize: 11 }
            Repeater {
                model: [
                    { id: "studio", label: "Studio" },
                    { id: "warm", label: "Warm" },
                    { id: "lab", label: "Lab" }
                ]
                delegate: Label {
                    text: modelData.label
                    color: lightArea.containsMouse ? "#60a5fa" : "#e2e8f0"
                    font.pixelSize: 11
                    MouseArea {
                        id: lightArea
                        anchors.fill: parent
                        anchors.margins: -8 // Easier to hit with a finger
                        hoverEnabled: true
                        onClicked: tabletBridge.applyLighting(modelData.id)
                    }
                }
            }
        }
    }

    // Bottom-center context-sensitive floating action menu (appears smoothly on Face / Edge selection)
    Rectangle {
        id: contextMenu
        visible: opacity > 0.01
        opacity: tabletBridge.selectionKind !== "none" ? 1.0 : 0.0
        Behavior on opacity { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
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

            // Actions populated dynamically from shared CommandRegistry
            Repeater {
                model: tabletBridge.validCommandLabels
                delegate: Button {
                    text: modelData
                    onClicked: tabletBridge.executeCommand(modelData)
                }
            }

            // Live dimension badge (tap to toggle inline numeric keypad)
            Button {
                id: dimBadge
                text: (tabletBridge.gizmoPreviewMm >= 0 ? "+" : "") +
                      tabletBridge.gizmoPreviewMm.toFixed(1) + " mm"
                onClicked: keypadPopup.open()
            }

            Button {
                text: "Clear"
                onClicked: tabletBridge.clearSelection()
            }
        }
    }

    // Floating 3D-aligned Drag Gizmo Arrow & inline numeric keypad (Shapr3D style)
    Rectangle {
        id: dragGizmo
        visible: tabletBridge.selectionKind === "face" || tabletBridge.selectionKind === "edge"
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.rightMargin: 28
        width: 48
        height: 120
        radius: 24
        color: "#e61e293b"
        border.color: "#3d82f6"
        border.width: 1.5

        ColumnLayout {
            anchors.centerIn: parent
            spacing: 6
            Label { text: "▲"; color: "#60a5fa"; font.pixelSize: 16; Layout.alignment: Qt.AlignHCenter }
            Label { text: "Drag"; color: "#cbd5e1"; font.pixelSize: 10; Layout.alignment: Qt.AlignHCenter }
            Label { text: "▼"; color: "#60a5fa"; font.pixelSize: 16; Layout.alignment: Qt.AlignHCenter }
        }

        DragHandler {
            target: null
            property real startY: 0
            onActiveChanged: {
                if (active) {
                    startY = centroid.position.y
                } else {
                    tabletBridge.commitGizmoDrag(tabletBridge.gizmoPreviewMm)
                }
            }
            onCentroidChanged: {
                if (active) {
                    const deltaMm = (startY - centroid.position.y) * 0.25
                    tabletBridge.updateGizmoPreview(deltaMm)
                }
            }
        }
    }

    Popup {
        id: keypadPopup
        modal: true
        anchors.centerIn: parent
        width: 240
        height: 120
        background: Rectangle { color: "#1e293b"; radius: 12; border.color: "#3d82f6"; border.width: 1.5 }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            Label { text: "Exact Dimension (mm)"; color: "#f8fafc"; font.bold: true }
            SpinBox {
                id: exactDimSpin
                objectName: "exactDimSpin"
                // SpinBox only stores whole numbers, so this one counts hundredths of a millimeter.
                readonly property int unitsPerMm: 100
                from: -500 * unitsPerMm
                to: 500 * unitsPerMm
                value: 5 * unitsPerMm
                stepSize: unitsPerMm
                editable: true
                validator: DoubleValidator {
                    bottom: exactDimSpin.from / exactDimSpin.unitsPerMm
                    top: exactDimSpin.to / exactDimSpin.unitsPerMm
                    decimals: 2
                    notation: DoubleValidator.StandardNotation
                    locale: exactDimSpin.locale.name
                }
                textFromValue: function(value, locale) {
                    return Number(value / unitsPerMm).toLocaleString(locale, "f", 2)
                }
                valueFromText: function(text, locale) {
                    return Math.round(Number.fromLocaleString(locale, text) * unitsPerMm)
                }
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { text: "Cancel"; onClicked: keypadPopup.close() }
                Button {
                    text: "Apply"
                    enabled: exactDimSpin.contentItem.acceptableInput
                    onClicked: {
                        // Take over typed text that was not confirmed with Enter yet.
                        exactDimSpin.value = exactDimSpin.valueFromText(
                            exactDimSpin.contentItem.text, exactDimSpin.locale)
                        tabletBridge.applyQuickDimension(exactDimSpin.value / exactDimSpin.unitsPerMm)
                        keypadPopup.close()
                    }
                }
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
