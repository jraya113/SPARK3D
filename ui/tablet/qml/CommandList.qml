import QtQuick

// A panel with groups of commands: [{ title, commands: [{ id, label, icon, active }] }]
Panel {
    id: list
    property string title: ""
    property var groups: []
    property real maximumHeight: 480
    property bool closable: true
    default property alias header: extra.data
    signal chosen(string command)
    signal closed()

    width: 236
    height: Math.min(maximumHeight, column.implicitHeight + 16)

    Flickable {
        anchors.fill: parent
        anchors.margins: 8
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height

        Column {
            id: column
            width: parent.width

            Item {
                width: parent.width
                height: 38
                visible: list.title.length > 0
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    x: 8
                    text: list.title
                    color: Theme.ink
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                IconButton {
                    visible: list.closable
                    anchors.right: parent.right
                    width: 38
                    height: 38
                    icon: "close"
                    Accessible.name: qsTr("Close")
                    onClicked: list.closed()
                }
            }
            Column {
                id: extra
                width: parent.width
            }
            Repeater {
                model: list.groups
                delegate: Column {
                    id: group
                    required property var modelData
                    width: column.width
                    Text {
                        textFormat: Text.PlainText
                        visible: group.modelData.title.length > 0 && list.groups.length > 1
                        text: group.modelData.title
                        color: Theme.quiet
                        font.pixelSize: 11
                        leftPadding: 8
                        topPadding: 8
                        bottomPadding: 4
                    }
                    Repeater {
                        model: group.modelData.commands
                        delegate: IconButton {
                            required property var modelData
                            wide: true
                            width: group.width
                            text: modelData.label
                            icon: modelData.icon
                            active: modelData.active === true
                            helpId: modelData.id
                            onClicked: list.chosen(modelData.id)
                        }
                    }
                }
            }
        }
    }
}
