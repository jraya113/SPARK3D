import QtQuick

// Everything around an open drawing: tools on the left, what belongs to the sheet on the right.
Item {
    id: controls
    readonly property var sheet: tabletBridge.sheet

    ToolMenu {
        tool: controls.sheet.tool === "" ? "tablet.drawing_select" : controls.sheet.tool
        groups: [
            { id: "tablet.drawing_select", label: qsTr("Select"), icon: "select" },
            { label: qsTr("Views"), icon: "base-views", tools: [
                { id: "baseViewsButton", label: qsTr("Base View"), icon: "base-views" },
                { id: "projectedViewButton", label: qsTr("Projected"), icon: "projected-view" },
                { id: "auxiliaryViewButton", label: qsTr("Auxiliary"), icon: "auxiliary-view" },
                { id: "drawingSectionButton", label: qsTr("Section"), icon: "drawing-section" },
                { id: "detailViewButton", label: qsTr("Detail"), icon: "detail-view" },
                { id: "overlayViewButton", label: qsTr("Overlay"), icon: "overlay-view" },
                { id: "draftViewButton", label: qsTr("Draft"), icon: "draft-view" },
                { id: "buildingViewButton", label: qsTr("Building"), icon: "building-view" },
                { id: "breakViewButton", label: qsTr("Break"), icon: "break-view" },
                { id: "breakOutButton", label: qsTr("Break Out"), icon: "break-out-view" },
                { id: "sliceViewButton", label: qsTr("Slice"), icon: "slice-view" },
                { id: "cropViewButton", label: qsTr("Crop"), icon: "crop-view" },
                { id: "flatViewButton", label: qsTr("Flat"), icon: "flat-pattern-view" }
            ] },
            { label: qsTr("Dimensions"), icon: "drawing-dimension", tools: [
                { id: "drawingDimensionButton", label: qsTr("Dimension"), icon: "drawing-dimension" },
                { id: "autoDimensionButton", label: qsTr("Automatic"), icon: "auto-dimension" },
                { id: "retrieveDimensionsButton", label: qsTr("Retrieve"), icon: "retrieve-dimensions" },
                { id: "baselineDimensionButton", label: qsTr("Baseline"), icon: "baseline-dimension" },
                { id: "chainDimensionButton", label: qsTr("Chain"), icon: "chain-dimension" },
                { id: "ordinateDimensionButton", label: qsTr("Ordinate"), icon: "ordinate-dimension" },
                { id: "arrangeDimensionsButton", label: qsTr("Arrange"), icon: "arrange-dimensions" }
            ] },
            { label: qsTr("Geometry"), icon: "center-mark", tools: [
                { id: "centerMarkButton", label: qsTr("Center"), icon: "center-mark" },
                { id: "centerLineButton", label: qsTr("Center Line"), icon: "center-line" },
                { id: "autoCentersButton", label: qsTr("Automatic"), icon: "auto-centers" },
                { id: "holeCircleButton", label: qsTr("Hole Circle"), icon: "hole-circle" },
                { id: "sheetLineButton", label: qsTr("Line"), icon: "sheet-line" },
                { id: "sheetRectangleButton", label: qsTr("Rectangle"), icon: "sheet-rectangle" },
                { id: "sheetCircleButton", label: qsTr("Circle"), icon: "sheet-circle" },
                { id: "sheetArcButton", label: qsTr("Arc"), icon: "sheet-arc" }
            ] },
            { label: qsTr("Notes"), icon: "drawing-text", tools: [
                { id: "drawingTextButton", label: qsTr("Text"), icon: "drawing-text" },
                { id: "leaderTextButton", label: qsTr("Leader"), icon: "leader-text" },
                { id: "holeNoteButton", label: qsTr("Hole Note"), icon: "hole-note" },
                { id: "chamferNoteButton", label: qsTr("Chamfer"), icon: "chamfer-note" },
                { id: "bendNoteButton", label: qsTr("Bend"), icon: "bend-note" },
                { id: "punchNoteButton", label: qsTr("Punch"), icon: "punch-note" }
            ] },
            { label: qsTr("Symbols"), icon: "surface-texture", tools: [
                { id: "surfaceTextureButton", label: qsTr("Surface"), icon: "surface-texture" },
                { id: "geometricToleranceButton", label: qsTr("Tolerance"), icon: "geometric-tolerance" },
                { id: "datumButton", label: qsTr("Datum"), icon: "datum" },
                { id: "weldSymbolButton", label: qsTr("Weld"), icon: "weld-symbol" },
                { id: "ownSymbolButton", label: qsTr("My Own"), icon: "own-symbol" }
            ] },
            { label: qsTr("Balloons"), icon: "balloon", tools: [
                { id: "balloonButton", label: qsTr("Balloon"), icon: "balloon" },
                { id: "autoBalloonButton", label: qsTr("Auto Balloon"), icon: "auto-balloon" },
                { id: "alignBalloonsButton", label: qsTr("Align"), icon: "align-balloons" },
                { id: "magneticLineButton", label: qsTr("Magnetic"), icon: "magnetic-line" }
            ] },
            { label: qsTr("Tables"), icon: "custom-table", tools: [
                { id: "partsListButton", label: qsTr("Parts List"), icon: "parts-list" },
                { id: "holeTableButton", label: qsTr("Hole Table"), icon: "hole-table" },
                { id: "bendTableButton", label: qsTr("Bends"), icon: "bend-table" },
                { id: "weldTableButton", label: qsTr("Welds"), icon: "weld-table" },
                { id: "cutTableButton", label: qsTr("Cut List"), icon: "cut-list" },
                { id: "versionsTableButton", label: qsTr("Sizes"), icon: "versions-table" },
                { id: "customTableButton", label: qsTr("Table"), icon: "custom-table" }
            ] },
            { label: qsTr("Revisions"), icon: "revision-table", tools: [
                { id: "revisionTableButton", label: qsTr("Revisions"), icon: "revision-table" },
                { id: "revisionCloudButton", label: qsTr("Cloud"), icon: "revision-cloud" },
                { id: "revisionMarkButton", label: qsTr("Mark"), icon: "revision-mark" }
            ] },
            { id: "insertPictureButton", label: qsTr("Image"), icon: "sheet-picture" }
        ]
    }
    ToolMenu {
        atRight: true
        groups: [
            { id: "sheetSetupButton", label: qsTr("Properties"), icon: "sheet-setup" },
            { label: qsTr("Sheets"), icon: "new-sheet", tools: [
                { id: "newSheetButton", label: qsTr("New Sheet"), icon: "new-sheet" },
                { id: "titleBlockButton", label: qsTr("Title Block"), icon: "title-block" },
                { id: "openTemplateButton", label: qsTr("Template"), icon: "open-template" },
                { id: "saveTemplateButton", label: qsTr("Save templ."), icon: "save-template" }
            ] },
            { label: qsTr("Format"), icon: "drawing-styles", tools: [
                { id: "drawingStylesButton", label: qsTr("Styles"), icon: "drawing-styles" },
                { id: "drawingLayersButton", label: qsTr("Layers"), icon: "drawing-layers" }
            ] },
            { label: qsTr("Export"), icon: "export-pdf", tools: [
                { id: "exportDrawingButton", label: qsTr("PDF"), icon: "export-pdf" },
                { id: "exportDrawingDxfButton", label: qsTr("DXF"), icon: "export-drawing-dxf" },
                { id: "exportDrawingDwgButton", label: qsTr("DWG"), icon: "export-drawing-dwg" }
            ] }
        ]
    }

    // What can be done with the selected thing
    Panel {
        visible: controls.sheet.hasSelection
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.gap + (controls.sheet.sheets.length > 1 ? 62 : 0)
        anchors.horizontalCenter: parent.horizontalCenter
        width: choices.implicitWidth + 12
        height: 64
        Row {
            id: choices
            anchors.centerIn: parent
            IconButton { width: 68; text: qsTr("Edit"); icon: "edit-feature"; helpId: "tablet.drawing_edit"; onClicked: tabletBridge.run("tablet.drawing_edit") }
            IconButton { width: 68; text: qsTr("Delete"); icon: "delete"; helpId: "tablet.drawing_delete"; onClicked: tabletBridge.run("tablet.drawing_delete") }
        }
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
                textFormat: Text.PlainText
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
