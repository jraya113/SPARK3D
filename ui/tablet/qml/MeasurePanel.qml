import QtQuick

// The sizes of the measured items.
Panel {
    id: panel
    readonly property var measure: tabletBridge.measure
    width: 290
    height: column.implicitHeight + 20

    Column {
        id: column
        x: 14
        y: 8
        width: parent.width - 28
        spacing: 6
        Item {
            width: parent.width
            height: 34
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Measure")
                color: Theme.ink
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            IconButton {
                anchors.right: parent.right
                anchors.rightMargin: -8
                width: 38
                height: 38
                icon: "close"
                helpId: "measureButton"
                Accessible.name: qsTr("Stop measuring")
                onClicked: tabletBridge.toggleMeasure()
            }
        }
        Repeater {
            model: panel.measure.rows
            delegate: Item {
                id: row
                required property var modelData
                width: column.width
                height: 20
                Text {
                    textFormat: Text.PlainText
                    text: row.modelData.label
                    color: Theme.quiet
                    font.pixelSize: 13
                }
                Text {
                    textFormat: Text.PlainText
                    anchors.right: parent.right
                    text: row.modelData.value
                    color: Theme.ink
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                }
            }
        }
        Text {
            textFormat: Text.PlainText
            width: parent.width
            visible: text.length > 0
            text: panel.measure.error.length > 0 ? panel.measure.error : panel.measure.hint
            wrapMode: Text.WordWrap
            color: panel.measure.error.length > 0 ? "#b3261e" : Theme.quiet
            font.pixelSize: 12
        }
    }
}
