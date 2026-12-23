import QtQuick

// A slim column of groups. A tap opens the commands of a group beside it, and choosing one closes them.
Item {
    id: menu
    property var groups: [] // { label, icon, tools: [{ id, label, icon }] }, or { id, label, icon } for a single command
    property string tool: "" // The command that is active
    property bool atRight: false
    property int open: -1

    anchors.fill: parent

    function find(group) {
        const tools = group.tools || []
        for (let i = 0; i < tools.length; ++i) {
            if (tools[i].id === menu.tool) return tools[i]
        }
        return null
    }

    // Closing the group takes its buttons away, so they leave the rest to the menu.
    function run(id) {
        menu.open = -1
        tabletBridge.run(id)
    }

    // A tap beside the commands puts them away.
    MouseArea {
        anchors.fill: parent
        visible: menu.open >= 0
        onPressed: menu.open = -1
    }

    Panel {
        id: bar
        x: menu.atRight ? menu.width - width - Theme.gap : Theme.gap
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 26
        width: 80
        height: Math.min(menu.height - 150, column.implicitHeight + 12)
        Flickable {
            anchors.fill: parent
            anchors.margins: 6
            contentHeight: column.implicitHeight
            clip: true
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: column
                spacing: 2
                Repeater {
                    model: menu.groups
                    delegate: IconButton {
                        id: entry
                        required property int index
                        required property var modelData
                        // The group shows the command that is in use.
                        readonly property var used: menu.find(modelData)
                        width: 68
                        text: modelData.label
                        icon: used ? used.icon : modelData.icon
                        active: menu.open === index || used !== null || (modelData.id !== undefined && modelData.id === menu.tool)
                        helpId: modelData.id || ""
                        onClicked: {
                            if (modelData.id !== undefined) {
                                menu.run(modelData.id)
                            } else {
                                commands.anchorY = entry.mapToItem(menu, 0, 0).y
                                menu.open = menu.open === index ? -1 : index
                            }
                        }
                    }
                }
            }
        }
    }

    Panel {
        id: commands
        property real anchorY: 0
        visible: menu.open >= 0
        x: menu.atRight ? bar.x - width - 8 : bar.x + bar.width + 8
        y: Math.max(Theme.gap, Math.min(menu.height - height - Theme.gap, anchorY - 6))
        width: grid.implicitWidth + 12
        height: grid.implicitHeight + 12
        Grid {
            id: grid
            x: 6
            y: 6
            columns: 2
            Repeater {
                model: menu.open >= 0 ? menu.groups[menu.open].tools : []
                delegate: IconButton {
                    required property var modelData
                    width: 76
                    text: modelData.label
                    icon: modelData.icon
                    active: menu.tool === modelData.id
                    helpId: modelData.id
                    onClicked: menu.run(modelData.id)
                }
            }
        }
    }
}
