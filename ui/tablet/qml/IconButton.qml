import QtQuick

// An icon with a short label below it, or beside it when `wide`.
Rectangle {
    id: button
    property string text: ""
    property string icon: ""
    property bool active: false
    property bool wide: false
    property bool strong: false // The main action of a panel
    signal clicked()

    implicitWidth: wide ? label.implicitWidth + (icon.length > 0 ? 58 : 32) : 60
    implicitHeight: wide ? Theme.touch : 52
    radius: 9
    color: strong ? (area.pressed ? Qt.darker(Theme.accent, 1.15) : Theme.accent)
                  : active ? Theme.accentSoft : area.pressed ? Theme.pressed : "transparent"
    opacity: enabled ? 1.0 : 0.35
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: button.clicked()

    CommandIcon {
        id: picture
        name: button.icon
        visible: button.icon.length > 0
        x: button.wide ? 12 : (button.width - width) / 2
        y: button.wide ? (button.height - height) / 2 : 6
    }
    Text {
        id: label
        text: button.text
        color: button.strong ? "#ffffff" : button.active ? Theme.accent : Theme.ink
        font.pixelSize: button.wide ? 14 : 10
        font.weight: button.strong || button.active ? Font.DemiBold : Font.Normal
        elide: Text.ElideRight
        horizontalAlignment: button.wide && button.icon.length > 0 ? Text.AlignLeft : Text.AlignHCenter
        x: button.wide && button.icon.length > 0 ? 46 : 1
        y: button.wide ? (button.height - height) / 2 : button.height - height - 4
        width: button.width - x - (x > 1 ? 4 : 1)
    }
    MouseArea {
        id: area
        anchors.fill: parent
        onClicked: button.clicked()
    }
}
