import QtQuick
import "qrc:/spark3d/ui/tablet/qml"

// Says that files are missing that the open one needs, and offers to look for them.
Panel {
    id: note
    signal later()
    x: 8
    y: 8
    width: Math.min(parent.width - 16, 440)
    height: noteText.implicitHeight + 64
    Text {
        textFormat: Text.PlainText
        id: noteText
        x: 14
        y: 12
        width: parent.width - 28
        text: phone.missing.length === 0 ? ""
            : phone.missing.length === 1 ? qsTr("The part %1 is in another file.").arg(phone.missing[0])
                                         : qsTr("%1 parts are in other files, such as %2.").arg(phone.missing.length).arg(phone.missing[0])
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        maximumLineCount: 3
        elide: Text.ElideRight
        color: Theme.ink
        font.pixelSize: 14
    }
    Row {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 6
        IconButton {
            height: 40
            wide: true
            text: qsTr("Not now")
            onClicked: note.later()
        }
        IconButton {
            height: 40
            wide: true
            active: true
            text: qsTr("Choose the folder")
            onClicked: phone.pickPartFolder()
        }
    }
}
