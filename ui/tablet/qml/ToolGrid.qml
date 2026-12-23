import QtQuick

// Commands in two columns, for an open sketch or drawing.
Panel {
    id: toolGrid
    property var tools: [] // { id, label, icon, needsSelection }
    property string caption: ""
    property string tool: "" // The command that is active
    property bool hasSelection: false

    width: 136
    height: Math.min(parent.height - 150, grid.implicitHeight + 38)
    Text {
        textFormat: Text.PlainText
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
                    active: toolGrid.tool === modelData.id
                    helpId: modelData.id
                    usable: modelData.needsSelection !== true || toolGrid.hasSelection
                    onClicked: tabletBridge.run(modelData.id)
                }
            }
        }
    }
}
