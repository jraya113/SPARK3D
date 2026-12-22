import QtQuick

// Everything around an open sketch: drawing tools on the left, constraints on the right.
Item {
    id: controls
    readonly property var sketch: tabletBridge.sketch

    component ToolGrid: Panel {
        id: toolGrid
        property var tools: []
        property string caption: ""
        width: 136
        height: Math.min(parent.height - 150, grid.implicitHeight + 38)
        Text {
            x: 12
            y: 9
            text: toolGrid.caption
            color: Theme.quiet
            font.pixelSize: 11
        }
        Flickable {
            anchors.fill: parent
            anchors.margins: 6
            anchors.topMargin: 28
            contentHeight: grid.implicitHeight
            clip: true
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            Grid {
                id: grid
                columns: 2
                Repeater {
                    model: toolGrid.tools
                    delegate: IconButton {
                        required property var modelData
                        width: 62
                        text: modelData.label
                        icon: modelData.icon
                        active: controls.sketch.tool === modelData.id ||
                                (modelData.id === "sketch.construction" && controls.sketch.construction)
                        helpId: modelData.id
                        usable: modelData.needsSelection !== true || controls.sketch.hasSelection
                        onClicked: tabletBridge.run(modelData.id)
                    }
                }
            }
        }
    }

    ToolGrid {
        anchors.left: parent.left
        anchors.leftMargin: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        caption: qsTr("Draw")
        tools: [
            { id: "sketch.select", label: qsTr("Select"), icon: "select" },
            { id: "sketch.line", label: qsTr("Line"), icon: "line" },
            { id: "sketch.rect", label: qsTr("Rect"), icon: "rectangle" },
            { id: "sketch.circle", label: qsTr("Circle"), icon: "circle" },
            { id: "sketch.arc", label: qsTr("Arc"), icon: "arc" },
            { id: "sketch.arc3", label: qsTr("3-pt arc"), icon: "arc-3-point" },
            { id: "sketch.spline", label: qsTr("Spline"), icon: "spline" },
            { id: "sketch.ellipse", label: qsTr("Ellipse"), icon: "ellipse" },
            { id: "sketch.polygon", label: qsTr("Polygon"), icon: "polygon" },
            { id: "sketch.slot", label: qsTr("Slot"), icon: "slot" },
            { id: "sketch.point", label: qsTr("Point"), icon: "sketch-point" },
            { id: "sketch.text", label: qsTr("Text"), icon: "sketch-text" },
            { id: "sketch.fillet", label: qsTr("Fillet"), icon: "sketch-fillet" },
            { id: "sketch.chamfer", label: qsTr("Chamfer"), icon: "sketch-chamfer" },
            { id: "sketch.project", label: qsTr("Project"), icon: "project-edge" },
            { id: "sketch.trim", label: qsTr("Trim"), icon: "trim" },
            { id: "sketch.extend", label: qsTr("Extend"), icon: "extend" },
            { id: "sketch.split", label: qsTr("Split"), icon: "split" },
            { id: "sketch.offset", label: qsTr("Offset"), icon: "offset", needsSelection: true },
            { id: "sketch.mirror", label: qsTr("Mirror"), icon: "sketch-mirror", needsSelection: true },
            { id: "sketch.move", label: qsTr("Move"), icon: "move", needsSelection: true },
            { id: "sketch.rotate", label: qsTr("Rotate"), icon: "rotate", needsSelection: true },
            { id: "sketch.pattern_rect", label: qsTr("Pattern"), icon: "sketch-pattern-rect", needsSelection: true },
            { id: "sketch.pattern_circ", label: qsTr("Circular"), icon: "sketch-pattern-circ", needsSelection: true }
        ]
    }
    ToolGrid {
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        caption: qsTr("Constrain")
        tools: [
            { id: "sketch.dimension", label: qsTr("Dimension"), icon: "sketch-dimension", needsSelection: true },
            { id: "sketch.construction", label: qsTr("Constr. line"), icon: "construction-line" },
            { id: "sketch.horiz", label: qsTr("Horizontal"), icon: "horizontal", needsSelection: true },
            { id: "sketch.vert", label: qsTr("Vertical"), icon: "vertical", needsSelection: true },
            { id: "sketch.parallel", label: qsTr("Parallel"), icon: "parallel", needsSelection: true },
            { id: "sketch.perp", label: qsTr("Perpend."), icon: "perpendicular", needsSelection: true },
            { id: "sketch.coincident", label: qsTr("Coincident"), icon: "coincident", needsSelection: true },
            { id: "sketch.tangent", label: qsTr("Tangent"), icon: "tangent", needsSelection: true },
            { id: "sketch.equal", label: qsTr("Equal"), icon: "equal", needsSelection: true },
            { id: "sketch.concentric", label: qsTr("Concentric"), icon: "concentric", needsSelection: true },
            { id: "sketch.symmetric", label: qsTr("Symmetric"), icon: "symmetric", needsSelection: true },
            { id: "sketch.delete", label: qsTr("Delete"), icon: "delete", needsSelection: true }
        ]
    }

    Panel {
        anchors.top: parent.top
        anchors.topMargin: Theme.gap
        anchors.horizontalCenter: parent.horizontalCenter
        width: row.implicitWidth + 12
        height: 54
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 4
            IconButton { icon: "undo"; helpId: "edit.undo"; text: qsTr("Undo"); height: 46; width: 50; onClicked: tabletBridge.undo() }
            IconButton { icon: "redo"; helpId: "edit.redo"; text: qsTr("Redo"); height: 46; width: 50; onClicked: tabletBridge.redo() }
            IconButton { icon: "fit"; helpId: "view.fit_all"; text: qsTr("Fit"); height: 46; width: 50; onClicked: tabletBridge.fitAll() }
            IconButton { icon: "look-at"; helpId: "view.look_at"; text: qsTr("Look at"); height: 46; width: 56; onClicked: tabletBridge.run("view.look_at") }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(110, status.implicitWidth + 16)
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Sketch")
                    color: Theme.ink
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                }
                Text {
                    id: status
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: text.length > 0
                    text: controls.sketch.status
                    color: Theme.quiet
                    font.pixelSize: 11
                }
            }
            IconButton { wide: true; helpId: "sketch.cancel"; text: qsTr("Cancel"); onClicked: tabletBridge.run("sketch.cancel") }
            IconButton { wide: true; strong: true; helpId: "sketch.finish"; text: qsTr("Done"); onClicked: tabletBridge.finishSketch() }
        }
    }
}
