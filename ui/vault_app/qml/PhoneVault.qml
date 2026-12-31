import QtQuick
import "qrc:/spark3d/ui/tablet/qml"
import "qrc:/spark3d/ui/vault/qml"

// Spark Vault on a phone: the page for finding a file, and a message over its lower edge.
Item {
    id: root
    property string message: ""
    property bool dark: false
    readonly property color behind: Theme.page
    signal darkWanted(bool on)
    signal manualWanted()
    signal aboutWanted()

    Binding { target: Theme; property: "dark"; value: root.dark }

    function goBack() {
        if (help.visible) {
            help.visible = false
            return true
        }
        if (message.length > 0) {
            message = ""
            return true
        }
        return page.goBack()
    }

    VaultPage {
        id: page
        objectName: "vaultPage"
        isProgram: true
        anchors.fill: parent
        corner: Row {
            IconButton {
                objectName: "vaultDarkButton"
                width: Theme.touch
                height: Theme.touch
                icon: root.dark ? "light-theme" : "dark-theme"
                Accessible.name: root.dark ? qsTr("Light colors") : qsTr("Dark colors")
                onClicked: root.darkWanted(!root.dark)
            }
            IconButton {
                objectName: "vaultHelpButton"
                width: Theme.touch
                height: Theme.touch
                icon: "help"
                Accessible.name: qsTr("Help")
                onClicked: help.visible = true
            }
        }
    }
    MouseArea {
        id: help
        objectName: "vaultHelp"
        visible: false
        anchors.fill: parent
        onClicked: visible = false
        Panel {
            anchors { top: parent.top; topMargin: 60; right: parent.right; rightMargin: 12 }
            width: 220
            height: choices.height + 16
            Column {
                id: choices
                x: 8
                y: 8
                width: parent.width - 16
                IconButton {
                    objectName: "vaultManualButton"
                    width: parent.width
                    wide: true
                    icon: "help"
                    text: qsTr("Manual")
                    onClicked: { help.visible = false; root.manualWanted() }
                }
                IconButton {
                    objectName: "vaultAboutButton"
                    width: parent.width
                    wide: true
                    icon: "about"
                    text: qsTr("About Spark Vault")
                    onClicked: { help.visible = false; root.aboutWanted() }
                }
            }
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
