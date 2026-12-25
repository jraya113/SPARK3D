import QtQuick

// Commands in two columns, for an open sketch or drawing.
Panel {
    id: toolGrid
    property var tools: [] // { id, label, icon, needsSelection }
    property string caption: ""
    property string tool: "" // The command that is active
    property bool hasSelection: false

    property int columns: 2
    signal more()   // "More" was tapped
    signal chosen() // A command was tapped

    width: 12 + 62 * columns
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
            columns: toolGrid.columns
            Repeater {
                model: toolGrid.tools
                delegate: IconButton {
                    required property var modelData
                    width: 62
                    text: modelData.label
                    icon: modelData.icon
                    active: toolGrid.tool === modelData.id
                    helpId: modelData.id === "more" ? "" : modelData.id
                    usable: modelData.needsSelection !== true || toolGrid.hasSelection
                    onClicked: {
                        if (modelData.id === "more") {
                            toolGrid.more()
                        } else {
                            toolGrid.chosen()
                            tabletBridge.run(modelData.id)
                        }
                    }
                }
            }
        }
    }
}
