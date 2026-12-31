import QtQuick
import "qrc:/spark3d/ui/tablet/qml"
import "qrc:/spark3d/ui/vault/qml"

// Spark Vault on a phone: the page for finding a file, and a message over its lower edge.
Item {
    id: root
    property string message: ""
    property bool dark: false
    readonly property color behind: Theme.page
    signal finished()
    signal darkWanted(bool on)

    Binding { target: Theme; property: "dark"; value: root.dark }

    function goBack() {
        if (message.length > 0) {
            message = ""
            return true
        }
        return page.goBack()
    }

    VaultPage {
        id: page
        objectName: "vaultPage"
        anchors.fill: parent
        onClosed: root.finished()
        corner: IconButton {
            objectName: "vaultDarkButton"
            width: Theme.touch
            height: Theme.touch
            icon: root.dark ? "light-theme" : "dark-theme"
            Accessible.name: root.dark ? qsTr("Light colors") : qsTr("Dark colors")
            onClicked: root.darkWanted(!root.dark)
        }
    }
    Rectangle {
        objectName: "vaultMessage"
        visible: root.message.length > 0
        anchors { bottom: parent.bottom; bottomMargin: 20; horizontalCenter: parent.horizontalCenter }
        width: Math.min(parent.width - 24, 560)
        height: words.height + 28
        radius: Theme.radius
        color: Theme.note
        Text {
            id: words
            anchors.centerIn: parent
            width: parent.width - 32
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: "#ffffff"
            font.pixelSize: 15
            text: root.message
        }
        MouseArea { anchors.fill: parent; onClicked: root.message = "" }
    }
}
