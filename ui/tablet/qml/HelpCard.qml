import QtQuick

// What an icon does, with a link to its section in the manual. A finger that held the icon leaves
// the card open until the next touch. A mouse has to stay on the icon or go to the card.
Item {
    id: layer
    readonly property var help: tabletBridge.help
    readonly property bool open: help.id !== undefined
    readonly property bool held: open && help.held
    readonly property real iconX: open ? help.x : 0
    readonly property real iconY: open ? help.y : 0
    readonly property real iconWidth: open ? help.width : 0
    readonly property real iconHeight: open ? help.height : 0

    MouseArea {
        anchors.fill: parent
        enabled: layer.held
        onPressed: tabletBridge.hideHelp()
    }

    Rectangle {
        id: card
        objectName: "helpCard"
        visible: layer.open
        // Clear of the finger: below icons at the top, otherwise beside the icon.
        readonly property bool below: layer.iconY < 80
        readonly property bool toTheRight: layer.iconX + layer.iconWidth / 2 < layer.width / 2
        x: Math.max(Theme.gap, Math.min(layer.width - width - Theme.gap,
               below ? layer.iconX + layer.iconWidth / 2 - width / 2
                     : toTheRight ? layer.iconX + layer.iconWidth + Theme.gap
                                  : layer.iconX - width - Theme.gap))
        y: Math.max(Theme.gap, Math.min(layer.height - height - Theme.gap,
               below ? layer.iconY + layer.iconHeight + Theme.gap : layer.iconY))
        width: 280
        height: column.implicitHeight + 20
        radius: Theme.radius
        color: Theme.panel
        border.color: Theme.line

        // Touches here do not close the card, and a mouse here keeps it open.
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            onContainsMouseChanged: if (layer.open) tabletBridge.hoverHelp(layer.help.id, containsMouse)
        }

        Column {
            id: column
            x: 14
            y: 10
            width: parent.width - 28
            spacing: 6
            Text {
                width: parent.width
                text: layer.open ? layer.help.title : ""
                textFormat: Text.PlainText
                color: Theme.ink
                font.pixelSize: 15
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                text: layer.open ? layer.help.text : ""
                textFormat: Text.StyledText
                color: Theme.ink
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
            IconButton {
                objectName: "helpLink"
                wide: true
                x: -8
                icon: "help"
                text: qsTr("Open in the manual")
                active: true
                helpId: layer.open ? layer.help.id : "" // A mouse on the link keeps the card open too
                keepsHelp: true
                onClicked: tabletBridge.openManual()
            }
            IconButton {
                objectName: "helpAsk"
                visible: tabletBridge.canAsk
                wide: true
                x: -8
                icon: "voice"
                text: qsTr("Ask a question")
                helpId: layer.open ? layer.help.id : ""
                keepsHelp: true
                onClicked: tabletBridge.askManual()
            }
        }
    }
}
