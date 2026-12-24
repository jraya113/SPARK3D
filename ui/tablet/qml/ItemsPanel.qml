import QtQuick

// The bodies and sketches of the document.
Panel {
    id: panel
    width: 260

    Text {
        textFormat: Text.PlainText
        id: title
        x: 14
        y: 12
        text: qsTr("Items")
        color: Theme.ink
        font.pixelSize: 15
        font.weight: Font.DemiBold
    }
    IconButton {
        anchors.right: parent.right
        anchors.margins: 6
        y: 4
        height: 38
        wide: true
        visible: tabletBridge.hasHidden
        text: qsTr("Show all")
        helpId: "tablet.show_all"
        onClicked: tabletBridge.showAll()
    }
    ListView {
        anchors.fill: parent
        anchors.margins: 6
        anchors.topMargin: 46
        clip: true
        model: tabletBridge.items
        delegate: Item {
            id: row
            required property var modelData
            width: ListView.view.width
            height: Theme.touch
            opacity: modelData.shown ? 1.0 : 0.45
            IconButton {
                wide: true
                width: parent.width - (eye.visible ? 46 : 0)
                text: row.modelData.name
                icon: row.modelData.icon
                active: row.modelData.selected
                elide: Text.ElideMiddle // Copies differ at the end of their names
                onClicked: tabletBridge.selectItem(row.modelData.id)
            }
            IconButton {
                id: eye
                visible: row.modelData.isBody
                anchors.right: parent.right
                width: 44
                height: 44
                icon: row.modelData.shown ? "show" : "hide"
                helpId: "tablet.toggle_body"
                Accessible.name: row.modelData.shown ? qsTr("Hide") : qsTr("Show")
                onClicked: tabletBridge.toggleVisible(row.modelData.id)
            }
        }
    }
}
