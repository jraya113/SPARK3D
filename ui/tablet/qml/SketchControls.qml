import QtQuick

// Everything around an open sketch: drawing tools on the left, constraints on the right.
Item {
    id: controls
    readonly property var sketch: tabletBridge.sketch
    property bool showsMore: false
    onVisibleChanged: showsMore = false

    ToolGrid {
        id: drawGrid
        onMore: controls.showsMore = !controls.showsMore
        onChosen: controls.showsMore = false
        anchors.left: parent.left
        anchors.leftMargin: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        caption: qsTr("Draw")
        tool: controls.sketch.tool
        hasSelection: controls.sketch.hasSelection
        tools: [
            { id: "sketch.select", label: qsTr("Select"), icon: "select" },
            { id: "more", label: qsTr("More"), icon: "more" },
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
        visible: controls.showsMore
        z: 1
        anchors.left: drawGrid.right
        anchors.leftMargin: 8
        anchors.verticalCenter: drawGrid.verticalCenter
        columns: 4
        caption: qsTr("More sketch tools")
        tool: controls.sketch.tool
        hasSelection: controls.sketch.hasSelection
        onChosen: controls.showsMore = false
        tools: [
            { id: "sketch.insert_drawing", label: qsTr("Drawing"), icon: "insert-drawing" },
            { id: "sketch.insert_picture", label: qsTr("Picture"), icon: "insert-picture" },
            { id: "sketch.insert_points", label: qsTr("Points"), icon: "insert-points" },
            { id: "sketch.mesh_section", label: qsTr("Mesh cut"), icon: "mesh-section" },
            { id: "sketch.rect_center", label: qsTr("Center rect"), icon: "rectangle-center" },
            { id: "sketch.rect_three_point", label: qsTr("3-pt rect"), icon: "rectangle-three-point" },
            { id: "sketch.rect_center_three_point", label: qsTr("3-pt center"), icon: "rectangle-center-three-point" },
            { id: "sketch.centerline", label: qsTr("Centerline"), icon: "centerline" },
            { id: "sketch.circle_two_point", label: qsTr("2-pt circle"), icon: "circle-two-point" },
            { id: "sketch.circle_three_point", label: qsTr("3-pt circle"), icon: "circle-three-point" },
            { id: "sketch.circle_tangent", label: qsTr("Tan. circle"), icon: "circle-tangent" },
            { id: "sketch.arc_tangent", label: qsTr("Tan. arc"), icon: "arc-tangent" },
            { id: "sketch.slot_overall", label: qsTr("Overall slot"), icon: "slot-overall" },
            { id: "sketch.slot_center", label: qsTr("Center slot"), icon: "slot-center" },
            { id: "sketch.slot_arc_three_point", label: qsTr("Arc slot"), icon: "slot-arc-three-point" },
            { id: "sketch.slot_arc_center", label: qsTr("Arc slot, c."), icon: "slot-arc-center" },
            { id: "sketch.spline_control", label: qsTr("Ctrl spline"), icon: "spline-control" },
            { id: "sketch.equation", label: qsTr("Equation"), icon: "equation-curve" },
            { id: "sketch.stretch", label: qsTr("Stretch"), icon: "sketch-stretch", needsSelection: true },
            { id: "sketch.auto_dimension", label: qsTr("Auto dim."), icon: "sketch-auto-dimension" },
            { id: "sketch.driven", label: qsTr("Driven dim."), icon: "driven-dimension" },
            { id: "sketch.slice", label: qsTr("Slice"), icon: "sketch-slice" },
            { id: "sketch.snaps", label: qsTr("Snaps"), icon: "sketch-snaps" },
            { id: "sketch.open_ends", label: qsTr("Open ends"), icon: "open-ends" },
            { id: "sketch.check_profile", label: qsTr("Check profile"), icon: "check-profile" },
            { id: "sketch.fix_conflict", label: qsTr("Fix conflict"), icon: "fix-conflict" },
            { id: "sketch.keep_relations", label: qsTr("Relations"), icon: "keep-relations" },
            { id: "sketch.show_constraints", label: qsTr("Show signs"), icon: "constraints-show" },
            { id: "sketch.hide_constraints", label: qsTr("Hide signs"), icon: "constraints-hide" }
        ]
    }
    ToolGrid {
        visible: !tabletBridge.pageCovered
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        caption: qsTr("Constrain")
        tool: controls.sketch.construction ? "sketch.construction" : ""
        hasSelection: controls.sketch.hasSelection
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
            { id: "sketch.collinear", label: qsTr("Collinear"), icon: "collinear", needsSelection: true },
            { id: "sketch.midpoint", label: qsTr("Midpoint"), icon: "sketch-midpoint", needsSelection: true },
            { id: "sketch.fix", label: qsTr("Fix"), icon: "fix-point", needsSelection: true },
            { id: "sketch.delete", label: qsTr("Delete"), icon: "delete", needsSelection: true }
        ]
    }

    Panel {
        anchors.top: parent.top
        anchors.topMargin: Theme.gap
        x: tabletBridge.pageCovered ? Theme.gap : (parent.width - width) / 2 // Beside the panel of a command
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
                    textFormat: Text.PlainText
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Sketch")
                    color: Theme.ink
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                }
                Text {
                    textFormat: Text.PlainText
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
