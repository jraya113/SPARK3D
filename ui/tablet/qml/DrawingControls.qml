import QtQuick

// Everything around an open drawing: tools on the left, what belongs to the sheet on the right.
Item {
    id: controls
    readonly property var sheet: tabletBridge.sheet

    ToolGrid {
        anchors.left: parent.left
        anchors.leftMargin: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        caption: qsTr("Add")
        tool: controls.sheet.tool === "" ? "tablet.drawing_select" : controls.sheet.tool
        tools: [
            { id: "tablet.drawing_select", label: qsTr("Select"), icon: "select" },
            { id: "baseViewsButton", label: qsTr("Base View"), icon: "base-views" },
            { id: "projectedViewButton", label: qsTr("Projected"), icon: "projected-view" },
            { id: "auxiliaryViewButton", label: qsTr("Auxiliary"), icon: "auxiliary-view" },
            { id: "drawingSectionButton", label: qsTr("Section"), icon: "drawing-section" },
            { id: "detailViewButton", label: qsTr("Detail"), icon: "detail-view" },
            { id: "breakViewButton", label: qsTr("Break"), icon: "break-view" },
            { id: "flatViewButton", label: qsTr("Flat"), icon: "flat-pattern-view" },
            { id: "drawingDimensionButton", label: qsTr("Dimension"), icon: "drawing-dimension" },
            { id: "baselineDimensionButton", label: qsTr("Baseline"), icon: "baseline-dimension" },
            { id: "chainDimensionButton", label: qsTr("Chain"), icon: "chain-dimension" },
            { id: "ordinateDimensionButton", label: qsTr("Ordinate"), icon: "ordinate-dimension" },
            { id: "centerMarkButton", label: qsTr("Center"), icon: "center-mark" },
            { id: "centerLineButton", label: qsTr("Center Line"), icon: "center-line" },
            { id: "holeCircleButton", label: qsTr("Hole Circle"), icon: "hole-circle" },
            { id: "drawingTextButton", label: qsTr("Text"), icon: "drawing-text" },
            { id: "leaderTextButton", label: qsTr("Leader"), icon: "leader-text" },
            { id: "surfaceTextureButton", label: qsTr("Surface"), icon: "surface-texture" },
            { id: "geometricToleranceButton", label: qsTr("Tolerance"), icon: "geometric-tolerance" },
            { id: "datumButton", label: qsTr("Datum"), icon: "datum" },
            { id: "weldSymbolButton", label: qsTr("Weld"), icon: "weld-symbol" },
            { id: "balloonButton", label: qsTr("Balloon"), icon: "balloon" },
            { id: "holeTableButton", label: qsTr("Hole Table"), icon: "hole-table" },
            { id: "sheetLineButton", label: qsTr("Line"), icon: "sheet-line" },
            { id: "sheetRectangleButton", label: qsTr("Rectangle"), icon: "sheet-rectangle" },
            { id: "sheetCircleButton", label: qsTr("Circle"), icon: "sheet-circle" },
            { id: "sheetArcButton", label: qsTr("Arc"), icon: "sheet-arc" },
            { id: "revisionCloudButton", label: qsTr("Cloud"), icon: "revision-cloud" },
            { id: "revisionMarkButton", label: qsTr("Mark"), icon: "revision-mark" }
        ]
    }
    ToolGrid {
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        caption: qsTr("Sheet")
        hasSelection: controls.sheet.hasSelection
        tools: [
            { id: "tablet.drawing_edit", label: qsTr("Edit"), icon: "edit-feature", needsSelection: true },
            { id: "tablet.drawing_delete", label: qsTr("Delete"), icon: "delete", needsSelection: true },
            { id: "autoDimensionButton", label: qsTr("Auto Dim."), icon: "auto-dimension" },
            { id: "arrangeDimensionsButton", label: qsTr("Arrange"), icon: "arrange-dimensions" },
            { id: "autoBalloonButton", label: qsTr("Balloons"), icon: "auto-balloon" },
            { id: "alignBalloonsButton", label: qsTr("Align"), icon: "align-balloons" },
            { id: "partsListButton", label: qsTr("Parts List"), icon: "parts-list" },
            { id: "bendTableButton", label: qsTr("Bends"), icon: "bend-table" },
            { id: "customTableButton", label: qsTr("Table"), icon: "custom-table" },
            { id: "revisionTableButton", label: qsTr("Revisions"), icon: "revision-table" },
            { id: "insertPictureButton", label: qsTr("Picture"), icon: "sheet-picture" },
            { id: "sheetSetupButton", label: qsTr("Setup"), icon: "sheet-setup" },
            { id: "newSheetButton", label: qsTr("New Sheet"), icon: "new-sheet" },
            { id: "titleBlockButton", label: qsTr("Title Block"), icon: "title-block" },
            { id: "openTemplateButton", label: qsTr("Template"), icon: "open-template" },
            { id: "saveTemplateButton", label: qsTr("Save templ."), icon: "save-template" },
            { id: "exportDrawingButton", label: qsTr("PDF"), icon: "export-pdf" },
            { id: "exportDrawingDxfButton", label: qsTr("DXF"), icon: "export-drawing-dxf" },
            { id: "exportDrawingDwgButton", label: qsTr("DWG"), icon: "export-drawing-dwg" }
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
            IconButton { icon: "undo"; helpId: "edit.undo"; text: qsTr("Undo"); height: 46; width: 50; usable: controls.sheet.canUndo; onClicked: tabletBridge.undo() }
            IconButton { icon: "redo"; helpId: "edit.redo"; text: qsTr("Redo"); height: 46; width: 50; usable: controls.sheet.canRedo; onClicked: tabletBridge.redo() }
            IconButton { icon: "fit"; helpId: "view.fit_all"; text: qsTr("Fit"); height: 46; width: 50; onClicked: tabletBridge.fitAll() }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: 110
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Drawing")
                color: Theme.ink
                font.pixelSize: 14
                font.weight: Font.DemiBold
            }
            IconButton { wide: true; strong: true; helpId: "tablet.drawing_done"; text: qsTr("Done"); onClicked: tabletBridge.run("tablet.drawing_done") }
        }
    }

    // The sheets, once there is more than one
    Panel {
        visible: controls.sheet.sheets.length > 1
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.gap
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 2 * Theme.gap, sheetRow.implicitWidth + 12)
        height: 54
        Flickable {
            anchors.fill: parent
            anchors.margins: 6
            contentWidth: sheetRow.implicitWidth
            clip: true
            interactive: contentWidth > width
            boundsBehavior: Flickable.StopAtBounds
            Row {
                id: sheetRow
                Repeater {
                    model: controls.sheet.sheets
                    delegate: IconButton {
                        required property int index
                        required property string modelData
                        wide: true
                        height: 42
                        text: modelData
                        active: controls.sheet.current === index
                        helpId: "tablet.drawing_sheets"
                        onClicked: tabletBridge.showSheet(index)
                    }
                }
            }
        }
    }
}
