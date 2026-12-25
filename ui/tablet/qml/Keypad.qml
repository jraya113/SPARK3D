import QtQuick

// Types an exact number. Also takes the keys of a hardware keyboard.
Panel {
    id: keypad
    property string title: ""
    property string unit: ""
    property string entry: ""
    property bool fresh: true // The first key replaces the value that was there
    property var accept: function(value) {}
    readonly property real number: Number(entry)
    readonly property bool valid: entry.length > 0 && entry !== "-" && entry !== "." && !isNaN(number)

    visible: false
    onVisibleChanged: if (!visible) focus = false // Or it would go on taking the keys
    width: 232
    height: column.height + 20

    function ask(newTitle, newUnit, value, onAccept) {
        title = newTitle
        unit = newUnit
        entry = String(Number(Number(value).toFixed(unit === "in" ? 5 : 3)))
        fresh = true
        accept = onAccept
        visible = true
        forceActiveFocus()
    }
    function press(key) {
        if (key === "back") {
            entry = fresh ? "" : entry.slice(0, -1)
        } else if (key === "sign") {
            entry = entry.startsWith("-") ? entry.slice(1) : "-" + entry
        } else if (key === "." && !fresh && entry.includes(".")) {
            return
        } else {
            entry = fresh ? key : entry + key
        }
        fresh = false
    }
    function apply() {
        if (valid) {
            visible = false
            accept(number)
        }
    }

    Keys.onPressed: function(event) {
        if (!visible) {
            event.accepted = false
            return
        }
        event.accepted = true
        if (event.text >= "0" && event.text <= "9" && event.text.length === 1) {
            press(event.text)
        } else if (event.text === "." || event.text === ",") {
            press(".")
        } else if (event.text === "-") {
            press("sign")
        } else if (event.key === Qt.Key_Backspace) {
            press("back")
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            apply()
        } else if (event.key === Qt.Key_Escape) {
            visible = false
        } else {
            event.accepted = false
        }
    }

    Column {
        id: column
        x: 10
        y: 10
        width: parent.width - 20
        spacing: 6

        Item {
            width: parent.width
            height: 48
            Text {
                textFormat: Text.PlainText
                text: keypad.title
                color: Theme.quiet
                font.pixelSize: 11
            }
            Text {
                textFormat: Text.PlainText
                y: 16
                width: parent.width - 44
                text: keypad.entry + " " + keypad.unit
                color: keypad.fresh ? Theme.accent : Theme.ink
                font.pixelSize: 22
                elide: Text.ElideLeft
            }
            IconButton {
                anchors.right: parent.right
                width: 40
                height: 40
                icon: "close"
                Accessible.name: qsTr("Close")
                onClicked: keypad.visible = false
            }
        }
        Grid {
            columns: 4
            spacing: 6
            Repeater {
                model: ["7", "8", "9", "back", "4", "5", "6", "sign", "1", "2", "3", "ok", "0", ".", "00", ""]
                delegate: Rectangle {
                    id: key
                    required property string modelData
                    readonly property bool isOk: modelData === "ok"
                    property string text: modelData === "back" ? "" : modelData === "sign" ? "±"
                                        : isOk ? qsTr("Done") : modelData
                    visible: modelData.length > 0
                    width: (column.width - 18) / 4
                    height: Theme.touch
                    radius: 9
                    color: isOk ? Theme.accent : keyArea.pressed ? Theme.line : Theme.pressed
                    opacity: isOk && !keypad.valid ? 0.4 : 1.0
                    CommandIcon { // The fonts of Android have no character for it
                        anchors.centerIn: parent
                        name: key.modelData === "back" ? "backspace" : ""
                    }
                    Text {
                        textFormat: Text.PlainText
                        anchors.centerIn: parent
                        text: key.text
                        color: key.isOk ? "#ffffff" : Theme.ink
                        font.pixelSize: key.isOk ? 14 : 18
                    }
                    MouseArea {
                        id: keyArea
                        anchors.fill: parent
                        onClicked: key.isOk ? keypad.apply() : keypad.press(key.modelData)
                    }
                }
            }
        }
    }
}
