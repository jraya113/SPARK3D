import QtQuick
import QtQuick.Controls.Basic // The native style of Windows refuses other backgrounds

// Everything around a photorealistic picture: the panels to choose from on the left, the open one on the right.
Item {
    id: controls
    readonly property var render: tabletBridge.render
    readonly property var progress: tabletBridge.renderProgress
    readonly property string open: tabletBridge.renderPanel
    readonly property var panels: [
        { id: "materials", help: "renderMaterialsButton", label: qsTr("Materials"), icon: "render-materials" },
        { id: "lighting", help: "renderLightingButton", label: qsTr("Lighting"), icon: "render-lighting" },
        { id: "background", help: "renderBackgroundButton", label: qsTr("Background"), icon: "render-background" },
        { id: "camera", help: "renderCameraButton", label: qsTr("Camera"), icon: "render-camera" },
        { id: "picture", help: "renderPictureButton", label: qsTr("Picture"), icon: "render-picture" }
    ]
    signal typeNumber(var control)

    // The picture stays clear of the panels.
    function placePicture() {
        tabletBridge.setRenderMargins(tabs.x + tabs.width + Theme.gap, bar.y + bar.height + Theme.gap,
                                      open.length > 0 ? panel.width + 2 * Theme.gap : Theme.gap, 56)
    }
    onOpenChanged: placePicture()
    onWidthChanged: placePicture()
    Component.onCompleted: placePicture()

    // --- Left: the panels ---
    Panel {
        id: tabs
        x: Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        width: 86
        height: tabColumn.implicitHeight + 8
        Column {
            id: tabColumn
            anchors.centerIn: parent
            Repeater {
                model: controls.panels
                delegate: IconButton {
                    required property var modelData
                    width: 78
                    text: modelData.label
                    icon: modelData.icon
                    active: controls.open === modelData.id
                    helpId: modelData.help
                    onClicked: tabletBridge.renderPanel = active ? "" : modelData.id
                }
            }
        }
    }

    // --- Top ---
    Panel {
        id: bar
        anchors.top: parent.top
        anchors.topMargin: Theme.gap
        anchors.horizontalCenter: parent.horizontalCenter
        width: row.implicitWidth + 12
        height: 54
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 4
            IconButton { icon: "undo"; helpId: "edit.undo"; text: qsTr("Undo"); height: 46; width: 50; usable: controls.render.canUndo; onClicked: tabletBridge.undo() }
            IconButton { icon: "redo"; helpId: "edit.redo"; text: qsTr("Redo"); height: 46; width: 50; usable: controls.render.canRedo; onClicked: tabletBridge.redo() }
            IconButton { icon: "fit"; helpId: "view.fit_all"; text: qsTr("Fit"); height: 46; width: 50; onClicked: tabletBridge.fitAll() }
            IconButton { icon: "home-view"; helpId: "view.iso"; text: qsTr("Home"); height: 46; width: 50; onClicked: tabletBridge.setView("home") }
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                width: 90
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Render")
                color: Theme.ink
                font.pixelSize: 14
                font.weight: Font.DemiBold
            }
            IconButton { wide: true; strong: true; helpId: "tablet.render_done"; text: qsTr("Done"); onClicked: tabletBridge.run("tablet.render_done") }
        }
    }

    // --- Right: the open panel ---
    Panel {
        id: panel
        objectName: "renderPanel"
        readonly property bool listsMaterials: controls.open === "materials"
        visible: controls.open.length > 0
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        y: Theme.gap
        width: 300
        height: listsMaterials ? parent.height - 2 * Theme.gap
                               : Math.min(parent.height - 2 * Theme.gap, 44 + inputs.height + 12)
        Text {
            textFormat: Text.PlainText
            x: 20
            y: 14
            text: (controls.panels.find(p => p.id === controls.open) || { label: "" }).label
            color: Theme.ink
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
        IconButton {
            anchors.right: parent.right
            anchors.margins: 4
            anchors.top: parent.top
            width: 40
            height: 40
            icon: "close"
            Accessible.name: qsTr("Close")
            onClicked: tabletBridge.renderPanel = ""
        }
        Flickable {
            id: scroll
            x: 12
            y: 44
            width: parent.width - 24
            height: panel.listsMaterials ? Math.min(inputs.height, parent.height / 2) : parent.height - y - 6
            contentHeight: inputs.height
            clip: true
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: inputs
                width: parent.width
                spacing: 2
                Repeater {
                    // Only their number, so that they stay while one of them is dragged
                    model: tabletBridge.renderControlCount
                    delegate: RenderInput {
                        required property int index
                        width: inputs.width
                        control: tabletBridge.renderControls[index] || ({})
                        onTypeNumber: controls.typeNumber(control)
                    }
                }
            }
        }
        TextField {
            id: searchField
            objectName: "renderMaterialSearch"
            visible: panel.listsMaterials
            onVisibleChanged: if (!visible) focus = false // Or the next tap would open the keyboard for it again.
            x: 12
            anchors.top: scroll.bottom
            anchors.topMargin: 4
            width: parent.width - 24
            height: Theme.touch
            leftPadding: 10
            placeholderText: qsTr("Search materials")
            inputMethodHints: Qt.ImhNoPredictiveText // As in the search for commands
            color: Theme.ink
            placeholderTextColor: Theme.quiet
            background: Rectangle {
                radius: 8
                color: Theme.panel
                border.color: searchField.activeFocus ? Theme.accent : Theme.line
            }
            onDisplayTextChanged: tabletBridge.searchMaterials(displayText)
            Component.onCompleted: tabletBridge.searchMaterials("")
        }
        GridView {
            id: grid
            objectName: "renderMaterialGrid"
            visible: panel.listsMaterials
            x: 12
            anchors.top: searchField.bottom
            anchors.topMargin: 8
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            width: parent.width - 24
            cellWidth: width / 3
            cellHeight: 104
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: visible ? tabletBridge.renderMaterials : []
            delegate: Rectangle {
                id: material
                required property int index
                required property var modelData
                property string text: modelData.name
                readonly property bool chosen: controls.render.material === modelData.id
                width: grid.cellWidth - 4
                height: grid.cellHeight - 4
                radius: 9
                color: chosen ? Theme.accentSoft : materialArea.pressed ? Theme.pressed : "transparent"
                border.color: chosen ? Theme.accent : "transparent"
                Accessible.role: Accessible.Button
                Accessible.name: text
                Image {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 4
                    width: 60
                    height: 60
                    smooth: true
                    source: material.modelData.id.length > 0
                            ? "image://spark-materials/" + material.index + "/" + encodeURIComponent(material.modelData.id) + "/" + tabletBridge.renderPictures : ""
                    cache: false
                }
                CommandIcon {
                    visible: material.modelData.id.length === 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 22
                    name: "part"
                }
                Text {
                    textFormat: Text.PlainText
                    x: 2
                    y: 66
                    width: parent.width - 4
                    height: 32
                    text: material.text
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    color: material.chosen ? Theme.accent : Theme.ink
                    font.pixelSize: 11
                }
                MouseArea {
                    id: materialArea
                    anchors.fill: parent
                    onClicked: tabletBridge.useMaterial(material.modelData.id)
                }
            }
        }
    }

    // --- Below the picture: how far it is ---
    Panel {
        readonly property bool saving: controls.progress.saving >= 0
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.gap
        x: (tabs.x + tabs.width + (panel.visible ? panel.x : controls.width) - width) / 2
        width: progressRow.implicitWidth + (saving ? 18 : 28)
        height: saving ? 40 : 32
        Row {
            id: progressRow
            anchors.centerIn: parent
            spacing: 10
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                text: controls.progress.saving >= 0 ? controls.progress.text + " " + Math.floor(100 * controls.progress.saving) + " %"
                                                    : controls.progress.text
                color: Theme.quiet
                font.pixelSize: 12
            }
            IconButton {
                visible: controls.progress.saving >= 0
                wide: true
                height: 32
                text: qsTr("Cancel")
                onClicked: tabletBridge.setRenderControl("renderCancel", 1)
            }
        }
    }
}
