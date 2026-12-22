import QtQuick

// Every step that made the model. Tap a step to change its numbers.
Panel {
    id: panel
    property string openStep: ""
    signal editValue(string feature, var parameter)
    width: 260

    Text {
        x: 14
        y: 12
        text: qsTr("History")
        color: Theme.ink
        font.pixelSize: 15
        font.weight: Font.DemiBold
    }
    Flickable {
        anchors.fill: parent
        anchors.margins: 6
        anchors.topMargin: 46
        clip: true
        contentHeight: steps.implicitHeight
        Column {
            id: steps
            width: parent.width
            Repeater {
                model: tabletBridge.history
                delegate: Column {
                    id: step
                    required property var modelData
                    readonly property bool open: panel.openStep === modelData.id
                    width: steps.width
                    IconButton {
                        wide: true
                        width: parent.width
                        text: step.modelData.name
                        icon: step.modelData.icon
                        active: step.open
                        onClicked: {
                            if (step.modelData.isSketch) {
                                tabletBridge.selectItem(step.modelData.id)
                            }
                            panel.openStep = step.open ? "" : step.modelData.id
                        }
                    }
                    Repeater {
                        model: step.open ? step.modelData.parameters : []
                        delegate: Item {
                            id: line
                            required property var modelData
                            width: step.width
                            height: Theme.touch
                            Text {
                                x: 46
                                anchors.verticalCenter: parent.verticalCenter
                                text: line.modelData.label
                                color: Theme.quiet
                                font.pixelSize: 13
                            }
                            Rectangle {
                                anchors.right: parent.right
                                anchors.rightMargin: 6
                                anchors.verticalCenter: parent.verticalCenter
                                width: number.implicitWidth + 20
                                height: 34
                                radius: 8
                                color: Theme.pressed
                                Text {
                                    id: number
                                    anchors.centerIn: parent
                                    text: Number(line.modelData.value.toFixed(3)) + " " + line.modelData.unit
                                    color: Theme.accent
                                    font.pixelSize: 13
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: panel.editValue(step.modelData.id, line.modelData)
                            }
                        }
                    }
                }
            }
        }
    }
}
