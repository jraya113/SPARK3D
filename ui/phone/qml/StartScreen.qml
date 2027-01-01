import QtQuick
import "qrc:/spark3d/ui/tablet/qml"

// Before a model is open: open one, or go back to one of the last.
Rectangle {
    id: screen
    color: "#f4f6f9"
    signal vaultWanted()

    MouseArea { anchors.fill: parent } // The view lies underneath.
    ListView {
        id: list
        objectName: "recentModels"
        width: Math.min(parent.width - 32, 520)
        height: parent.height
        anchors.horizontalCenter: parent.horizontalCenter
        boundsBehavior: Flickable.StopAtBounds
        spacing: 8
        model: phone.recents
        header: Column {
            width: list.width
            spacing: 12
            topPadding: screen.height > 560 ? 48 : 16
            bottomPadding: 12
            Image {
                objectName: "logo"
                width: Math.min(parent.width, 300)
                height: Math.round(width * implicitHeight / Math.max(1, implicitWidth))
                source: "image://spark-icons/logo"
                // Qt itself asks for as many pixels as the screen has for this height. No mipmap: on
                // OpenGL ES the smaller pictures of one can stay empty, and nothing shows.
                sourceSize.height: 136
                smooth: true
                Accessible.role: Accessible.Graphic
                Accessible.name: "Spark Designer"
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: qsTr("Look at 3D models, assemblies and drawings: Spark Designer documents, STEP, IGES, BREP, STL, 3MF, OBJ, PLY and glTF.")
                color: Theme.quiet
                wrapMode: Text.WordWrap
                font.pixelSize: 15
            }
            Row {
                id: buttons
                width: parent.width
                spacing: 10
                IconButton {
                    width: (buttons.width - 10) / 2
                    height: 54
                    wide: true
                    strong: true
                    text: qsTr("Open a file")
                    onClicked: phone.pickFiles()
                }
                IconButton {
                    width: (buttons.width - 10) / 2
                    height: 54
                    wide: true
                    color: "#ffffff"
                    border.color: Theme.line
                    text: qsTr("Try an example")
                    onClicked: phone.openExample()
                }
            }
            IconButton {
                objectName: "openVault"
                visible: phone.vaultPage.toString().length > 0
                width: parent.width
                height: 54
                wide: true
                color: "#ffffff"
                border.color: Theme.line
                icon: "pdm-open"
                text: qsTr("Open from Spark Vault")
                onClicked: screen.vaultWanted()
            }
            Text {
                textFormat: Text.PlainText
                visible: phone.recents.length > 0
                topPadding: 14
                text: qsTr("Recent")
                color: Theme.ink
                font.pixelSize: 17
                font.weight: Font.DemiBold
            }
        }
        delegate: Rectangle {
            id: row
            required property var modelData
            width: list.width
            height: 64
            radius: Theme.radius
            color: area.pressed ? Theme.pressed : "#ffffff"
            border.color: Theme.line
            Accessible.role: Accessible.Button
            Accessible.name: modelData.name
            MouseArea {
                id: area
                anchors.fill: parent
                onClicked: phone.openRecent(row.modelData.id)
            }
            CommandIcon {
                x: 16
                anchors.verticalCenter: parent.verticalCenter
                name: row.modelData.icon
            }
            Text {
                textFormat: Text.PlainText
                x: 54
                y: 12
                width: parent.width - x - 56
                elide: Text.ElideMiddle
                text: row.modelData.name
                color: Theme.ink
                font.pixelSize: 16
            }
            Text {
                textFormat: Text.PlainText
                x: 54
                y: 36
                text: row.modelData.kind + "  ·  " + row.modelData.opened
                color: Theme.quiet
                font.pixelSize: 12
            }
            IconButton {
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.touch
                height: Theme.touch
                icon: "close"
                Accessible.name: qsTr("Remove %1 from the list").arg(row.modelData.name)
                onClicked: phone.removeRecent(row.modelData.id)
            }
        }
        footer: Item {
            width: list.width
            height: 70
            IconButton {
                anchors.centerIn: parent
                wide: true
                text: qsTr("About Spark Designer")
                onClicked: tabletBridge.run("help.about")
            }
        }
    }
}
