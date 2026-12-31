import QtQuick

// An icon with a short label below it, or beside it when `wide`.
Rectangle {
    id: button
    property string text: ""
    property string icon: ""
    property bool active: false
    property bool wide: false
    property bool strong: false // The main action of a panel
    // Not `enabled`, because a grey button must still say what it does when it is held.
    property bool usable: true
    property string helpId: "" // The manual describes this command
    property bool keepsHelp: false // The link in the description itself
    property int elide: Text.ElideRight
    signal clicked()

    implicitWidth: wide ? label.implicitWidth + (icon.length > 0 ? 58 : 32) : 60
    implicitHeight: wide ? Theme.touch : 52
    radius: 9
    color: strong ? (area.pressed ? Qt.darker(Theme.accent, 1.15) : Theme.accent)
                  : active ? Theme.accentSoft : area.pressed ? Theme.pressed : "transparent"
    opacity: usable ? 1.0 : 0.35
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: if (button.usable) button.clicked()

    function showHelp(held) {
        tabletBridge.showHelp(helpId, mapToItem(null, 0, 0, width, height), held)
    }

    CommandIcon {
        id: picture
        name: button.icon
        visible: button.icon.length > 0
        x: button.wide ? 12 : (button.width - width) / 2
        y: button.wide || button.text.length === 0 ? (button.height - height) / 2 : 6
    }
    Text {
        textFormat: Text.PlainText
        id: label
        text: button.text
        color: button.strong ? Theme.accentText : button.active ? Theme.accent : Theme.ink
        font.pixelSize: button.wide ? 14 : 10
        font.weight: button.strong || button.active ? Font.DemiBold : Font.Normal
        elide: button.elide
        horizontalAlignment: button.wide && button.icon.length > 0 ? Text.AlignLeft : Text.AlignHCenter
        x: button.wide && button.icon.length > 0 ? 46 : 1
        y: button.wide ? (button.height - height) / 2 : button.height - height - 4
        width: button.width - x - (x > 1 ? 4 : 1)
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        property bool used: false // Its menu may be open now, and a description would cover it
        onPressed: {
            used = true
            if (!button.keepsHelp) tabletBridge.hideHelp()
        }
        onClicked: if (button.usable) button.clicked()
        onContainsMouseChanged: {
            if (!containsMouse) used = false
            if (button.helpId.length > 0) tabletBridge.hoverHelp(button.helpId, containsMouse)
        }
        onPressAndHold: if (!button.keepsHelp) button.showHelp(true)
    }
    Timer {
        interval: 700
        running: area.containsMouse && !area.used && button.helpId.length > 0 && !button.keepsHelp
        onTriggered: button.showHelp(false)
    }
}
