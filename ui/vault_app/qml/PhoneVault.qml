import QtQuick
import "qrc:/spark3d/ui/tablet/qml"
import "qrc:/spark3d/ui/vault/qml"

// Spark Vault on a phone: the page for finding a file, and a message over its lower edge.
Item {
    id: root
    property string message: ""
    signal finished()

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
    }
    Rectangle {
        objectName: "vaultMessage"
        visible: root.message.length > 0
        anchors { bottom: parent.bottom; bottomMargin: 20; horizontalCenter: parent.horizontalCenter }
        width: Math.min(parent.width - 24, 560)
        height: words.height + 28
        radius: Theme.radius
        color: Theme.ink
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
