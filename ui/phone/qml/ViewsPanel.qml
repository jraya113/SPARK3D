import QtQuick
import "qrc:/spark3d/ui/tablet/qml"

// The usual directions to look from.
Item {
    id: panel
    signal chosen()
    implicitHeight: grid.implicitHeight + 12

    Grid {
        id: grid
        x: 6
        y: 6
        columns: 4
        Repeater {
            model: [
                { id: "home", label: qsTr("Home"), icon: "home-view" },
                { id: "front", label: qsTr("Front"), icon: "" },
                { id: "right", label: qsTr("Right"), icon: "" },
                { id: "top", label: qsTr("Top"), icon: "" },
                { id: "back", label: qsTr("Back"), icon: "" },
                { id: "left", label: qsTr("Left"), icon: "" },
                { id: "bottom", label: qsTr("Bottom"), icon: "" }
            ]
            delegate: IconButton {
                required property var modelData
                width: (panel.width - 12) / 4
                height: Theme.touch
                wide: true
                text: modelData.label
                onClicked: {
                    tabletBridge.setView(modelData.id)
                    panel.chosen()
                }
            }
        }
    }
}
