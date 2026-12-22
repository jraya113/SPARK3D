import QtQuick

// A white floating surface. Touches on it do not reach the model underneath.
Rectangle {
    color: Theme.panel
    radius: Theme.radius
    border.color: Theme.line
    border.width: 1

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }
}
