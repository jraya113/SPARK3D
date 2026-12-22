import QtQuick

// What can be done with one step of the history.
Grid {
    id: commands
    required property var step
    columns: 3
    bottomPadding: 4

    component Command: IconButton { width: commands.width / 3 }

    Command {
        text: qsTr("Edit")
        icon: commands.step.isSketch ? "edit-sketch" : "edit-feature"
        enabled: !commands.step.suppressed && !commands.step.rolledBack
        onClicked: tabletBridge.editStep(commands.step.id)
    }
    Command {
        text: qsTr("Earlier")
        icon: "move-earlier"
        enabled: !commands.step.isFirst
        onClicked: tabletBridge.moveStep(commands.step.id, false)
    }
    Command {
        text: qsTr("Later")
        icon: "move-later"
        enabled: !commands.step.isLast
        onClicked: tabletBridge.moveStep(commands.step.id, true)
    }
    Command {
        text: commands.step.suppressed ? qsTr("Bring back") : qsTr("Suppress")
        icon: "suppress"
        active: commands.step.suppressed
        onClicked: tabletBridge.suppressStep(commands.step.id)
    }
    Command {
        text: qsTr("End here")
        icon: "end-of-part"
        enabled: !commands.step.isLast
        onClicked: tabletBridge.rollBackTo(commands.step.id)
    }
    Command {
        text: qsTr("Delete")
        icon: "delete"
        onClicked: tabletBridge.deleteStep(commands.step.id)
    }
}
