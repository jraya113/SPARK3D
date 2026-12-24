import QtQuick

// Every step that made the model. Tap a step to change its numbers, its place or the step itself.
Panel {
    id: panel
    property string openStep: ""
    signal editValue(string feature, var parameter)
    width: 260

    Text {
        textFormat: Text.PlainText
        x: 14
        y: 12
        text: qsTr("History")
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
        visible: tabletBridge.hasHost && tabletBridge.history.some(function(step) { return step.rolledBack })
        text: qsTr("To the end")
        icon: "end-of-part"
        helpId: "tablet.to_the_end"
        onClicked: tabletBridge.rollBackTo("")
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
                        opacity: step.modelData.suppressed || step.modelData.rolledBack ? 0.45 : 1.0
                        onClicked: {
                            if (step.modelData.isSketch) {
                                tabletBridge.selectItem(step.modelData.id)
                            }
                            panel.openStep = step.open ? "" : step.modelData.id
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: step.modelData.error.length > 0
                        width: parent.width
                        leftPadding: 46
                        rightPadding: 8
                        bottomPadding: 6
                        text: step.modelData.error
                        wrapMode: Text.WordWrap
                        color: "#b3261e"
                        font.pixelSize: 12
                    }
                    StepCommands {
                        visible: step.open && tabletBridge.hasHost
                        width: parent.width
                        step: step.modelData
                    }
                    Repeater {
                        model: step.open ? step.modelData.parameters : []
                        delegate: Item {
                            id: line
                            required property var modelData
                            width: step.width
                            height: Theme.touch
                            Text {
                                textFormat: Text.PlainText
                                x: 46
                                width: parent.width - x - 20 - number.parent.width
                                anchors.verticalCenter: parent.verticalCenter
                                text: line.modelData.label
                                wrapMode: Text.WordWrap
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
                                    textFormat: Text.PlainText
                                    id: number
                                    anchors.centerIn: parent
                                    text: line.modelData.isSwitch ? (line.modelData.value !== 0 ? qsTr("Yes") : qsTr("No"))
                                          : Number(line.modelData.value.toFixed(line.modelData.unit === "in" ? 4 : 3)) + " " + line.modelData.unit
                                    color: Theme.accent
                                    font.pixelSize: 13
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    if (line.modelData.isSwitch) {
                                        tabletBridge.setFeatureParameter(step.modelData.id, line.modelData.name, line.modelData.value !== 0 ? 0 : 1)
                                    } else {
                                        panel.editValue(step.modelData.id, line.modelData)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
