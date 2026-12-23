import QtQuick

// How the model is drawn: display mode, material and light.
Panel {
    id: panel
    width: 260
    height: column.implicitHeight + 24

    component Caption: Text {
        textFormat: Text.PlainText
        color: Theme.quiet
        font.pixelSize: 11
        topPadding: 6
    }

    Column {
        id: column
        x: 12
        y: 12
        width: parent.width - 24
        spacing: 6

        Text {
            textFormat: Text.PlainText
            text: qsTr("Appearance")
            color: Theme.ink
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
        Caption { text: qsTr("Display") }
        Row {
            Repeater {
                model: [
                    { id: "edges", help: "shadedEdgesButton", label: qsTr("Edges"), icon: "shaded-edges" },
                    { id: "shaded", help: "shadedButton", label: qsTr("Shaded"), icon: "shaded" },
                    { id: "wireframe", help: "wireframeButton", label: qsTr("Wireframe"), icon: "wireframe" }
                ]
                delegate: IconButton {
                    required property var modelData
                    width: column.width / 3
                    text: modelData.label
                    icon: modelData.icon
                    active: tabletBridge.displayMode === modelData.id
                    helpId: modelData.help
                    onClicked: tabletBridge.setDisplayMode(modelData.id)
                }
            }
        }
        Caption { text: qsTr("Finish") }
        ListView {
            width: parent.width
            height: 260
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: [{ id: "default", label: qsTr("Plain"), color: "#c3ccd8" }].concat(tabletBridge.appearances())
            delegate: Rectangle {
                id: material
                required property var modelData
                property string text: modelData.label
                width: column.width
                height: 40
                radius: 9
                color: area.pressed ? Theme.pressed : "transparent"
                Rectangle {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: 24
                    height: 24
                    radius: 12
                    color: material.modelData.color
                    border.color: Theme.line
                }
                Text {
                    textFormat: Text.PlainText
                    x: 44
                    anchors.verticalCenter: parent.verticalCenter
                    text: material.modelData.label
                    color: Theme.ink
                    font.pixelSize: 14
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                    onClicked: tabletBridge.applyAppearance(material.modelData.id)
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
    }
}
