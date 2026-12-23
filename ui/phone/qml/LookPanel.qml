import QtQuick
import "qrc:/spark3d/ui/tablet/qml"

// How the model is drawn. It scrolls, because a phone on its side is low.
Flickable {
    id: panel
    contentHeight: column.implicitHeight + 20
    implicitHeight: contentHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    component Caption: Text {
        textFormat: Text.PlainText
        color: Theme.quiet
        font.pixelSize: 12
        topPadding: 4
    }

    Column {
        id: column
        x: 12
        y: 8
        width: panel.width - 24
        spacing: 6

        Caption { text: qsTr("Display") }
        Row {
            Repeater {
                model: [
                    { id: "edges", label: qsTr("Edges"), icon: "shaded-edges" },
                    { id: "shaded", label: qsTr("Shaded"), icon: "shaded" },
                    { id: "wireframe", label: qsTr("Wireframe"), icon: "wireframe" }
                ]
                delegate: IconButton {
                    required property var modelData
                    width: column.width / 3
                    text: modelData.label
                    icon: modelData.icon
                    active: tabletBridge.displayMode === modelData.id
                    onClicked: tabletBridge.setDisplayMode(modelData.id)
                }
            }
        }
        Caption { text: qsTr("Light") }
        Row {
            Repeater {
                model: [
                    { id: "studio", label: qsTr("Studio") },
                    { id: "warm", label: qsTr("Warm") },
                    { id: "lab", label: qsTr("Lab") }
                ]
                delegate: IconButton {
                    required property var modelData
                    wide: true
                    width: column.width / 3
                    text: modelData.label
                    onClicked: tabletBridge.applyLighting(modelData.id)
                }
            }
        }
        Caption { text: qsTr("Finish") }
        Flow {
            width: parent.width
            Repeater {
                model: [{ id: "default", label: qsTr("Plain"), color: "#c3ccd8" }].concat(tabletBridge.appearances())
                delegate: Item {
                    id: finish
                    required property var modelData
                    width: column.width / Math.max(3, Math.floor(column.width / 90))
                    height: 62
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.label
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 4
                        width: 34
                        height: 34
                        radius: 17
                        color: finish.modelData.color
                        border.color: area.pressed ? Theme.accent : Theme.line
                        border.width: area.pressed ? 3 : 1
                    }
                    Text {
                        textFormat: Text.PlainText
                        y: 42
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        text: finish.modelData.label
                        color: Theme.ink
                        font.pixelSize: 11
                    }
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        onClicked: tabletBridge.applyAppearance(finish.modelData.id)
                    }
                }
            }
        }
    }
}
