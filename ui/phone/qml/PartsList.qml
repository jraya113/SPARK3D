import QtQuick
import "qrc:/spark3d/ui/tablet/qml"

// The parts of the model. Tap one to find it, or hide it with its eye.
Item {
    id: panel
    readonly property var parts: tabletBridge.items.filter(function(item) { return item.isBody })
    readonly property var found: {
        const words = search.displayText.trim().toLowerCase()
        return words.length === 0 ? parts : parts.filter(function(item) { return item.name.toLowerCase().includes(words) })
    }
    signal chosen()

    Text {
        textFormat: Text.PlainText
        x: 14
        y: 12
        text: panel.parts.length === 1 ? qsTr("1 part") : qsTr("%1 parts").arg(panel.parts.length)
        color: Theme.ink
        font.pixelSize: 15
        font.weight: Font.DemiBold
    }
    IconButton {
        anchors.right: parent.right
        anchors.rightMargin: 6
        height: 42
        wide: true
        visible: tabletBridge.hasHidden
        text: qsTr("Show all")
        onClicked: tabletBridge.showAll()
    }
    Rectangle {
        id: field
        visible: panel.parts.length > 8
        x: 10
        y: 42
        width: parent.width - 20
        height: visible ? 40 : 0
        radius: 10
        color: Theme.pressed
        CommandIcon {
            name: "search"
            x: 10
            anchors.verticalCenter: parent.verticalCenter
        }
        TextInput {
            id: search // displayText has the word that the keyboard of Android holds back until it is finished
            objectName: "partSearch"
            anchors.fill: parent
            anchors.leftMargin: 42
            anchors.rightMargin: 40
            verticalAlignment: TextInput.AlignVCenter
            clip: true
            color: Theme.ink
            font.pixelSize: 15
            inputMethodHints: Qt.ImhNoPredictiveText
            Accessible.name: qsTr("Search the parts")
            onAccepted: focus = false
        }
        Text {
            textFormat: Text.PlainText
            x: 42
            anchors.verticalCenter: parent.verticalCenter
            visible: search.displayText.length === 0
            text: qsTr("Search")
            color: Theme.quiet
            font.pixelSize: 15
        }
        IconButton {
            anchors.right: parent.right
            width: 40
            height: 40
            visible: search.displayText.length > 0
            icon: "close"
            Accessible.name: qsTr("Clear the search")
            onClicked: search.clear()
        }
    }
    ListView {
        id: list
        objectName: "partsList"
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        anchors.topMargin: field.y + field.height + 4
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // Only the number, so that the list stays where it is when an eye changes.
        model: panel.found.length
        delegate: Item {
            id: row
            required property int index
            readonly property var part: panel.found[index] || ({ id: "", name: "", shown: true })
            width: list.width
            height: Theme.touch
            IconButton {
                wide: true
                width: parent.width - 46
                opacity: row.part.shown ? 1.0 : 0.45
                text: row.part.name
                icon: "part"
                active: row.part.id.length > 0 && tabletBridge.selectionBody === row.part.id
                onClicked: {
                    if (!row.part.shown) {
                        tabletBridge.toggleVisible(row.part.id)
                    }
                    tabletBridge.selectItem(row.part.id)
                    panel.chosen()
                }
            }
            IconButton {
                anchors.right: parent.right
                width: Theme.touch
                height: Theme.touch - 2
                icon: row.part.shown ? "show" : "hide"
                Accessible.name: row.part.shown ? qsTr("Hide %1").arg(row.part.name) : qsTr("Show %1").arg(row.part.name)
                onClicked: tabletBridge.toggleVisible(row.part.id)
            }
        }
    }
}
