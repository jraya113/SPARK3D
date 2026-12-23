import QtQuick

// One thing to set in a panel of the photorealistic picture. The bridge tells which kind it is.
Item {
    id: input
    property var control: ({})
    property bool open: false // The choices or colors are shown
    readonly property string kind: control.kind || ""
    readonly property bool usable: control.usable === true
    signal typeNumber()

    height: kind === "slider" ? 58 : line.height + (open ? more.height : 0)
    visible: usable || control.id !== "renderPictureWidth" // Only for the person's own materials
    opacity: usable || kind === "text" ? 1.0 : 0.4
    onKindChanged: open = false
    onUsableChanged: if (!usable) open = false

    function set(value) {
        tabletBridge.setRenderControl(control.id, value)
    }

    // --- The line with the name and the value ---
    Rectangle {
        id: line
        property string text: input.kind === "button" ? input.control.label : "" // As other buttons have it
        visible: input.kind !== "slider"
        width: parent.width
        height: Math.max(Theme.touch - 2, name.implicitHeight + 12)
        radius: 9
        color: input.kind === "button" ? (area.pressed ? Theme.line : Theme.pressed) : area.pressed ? Theme.pressed : "transparent"
        Accessible.role: input.kind === "switch" ? Accessible.CheckBox : Accessible.Button
        Accessible.name: input.control.label || ""

        Text {
            textFormat: Text.PlainText
            id: name
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            width: input.kind === "text" ? parent.width - 16 : input.kind === "switch" ? parent.width - 68
                 : input.kind === "button" ? parent.width - 16 : Math.min(implicitWidth, 130)
            horizontalAlignment: input.kind === "button" ? Text.AlignHCenter : Text.AlignLeft
            text: input.kind !== "text" ? input.control.label || ""
                : input.control.label.length > 0 ? input.control.label + ": " + input.control.text : input.control.text
            wrapMode: Text.WordWrap
            color: Theme.ink
            font.pixelSize: input.kind === "text" ? 13 : 14
        }
        Text { // The value
            textFormat: Text.PlainText
            visible: input.kind === "choice" || input.kind === "number"
            anchors.left: name.right
            anchors.right: parent.right
            anchors.rightMargin: input.kind === "choice" ? 26 : 10
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignRight
            text: input.control.text || ""
            elide: Text.ElideRight
            color: Theme.accent
            font.pixelSize: 14
        }
        Text { // An arrow
            textFormat: Text.PlainText
            visible: input.kind === "choice"
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            text: "›"
            rotation: input.open ? -90 : 90
            color: Theme.quiet
            font.pixelSize: 18
        }
        Rectangle { // A switch
            readonly property bool on: input.control.value === 1
            visible: input.kind === "switch"
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: 44
            height: 26
            radius: 13
            color: on ? Theme.accent : Theme.line
            Rectangle {
                x: parent.on ? 21 : 3
                y: 3
                width: 20
                height: 20
                radius: 10
                color: "#ffffff"
                Behavior on x { NumberAnimation { duration: 90 } }
            }
        }
        Rectangle { // A color
            visible: input.kind === "color"
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: 44
            height: 26
            radius: 8
            color: input.kind === "color" ? input.control.text : "transparent"
            border.color: Theme.line
        }
        MouseArea {
            id: area
            anchors.fill: parent
            enabled: input.usable && input.kind !== "text"
            onClicked: {
                if (input.kind === "choice" || input.kind === "color") {
                    input.open = !input.open
                } else if (input.kind === "switch") {
                    input.set(input.control.value === 1 ? 0 : 1)
                } else if (input.kind === "number") {
                    input.typeNumber()
                } else {
                    input.set(1)
                }
            }
        }
    }

    // --- What to choose from ---
    Loader {
        id: more
        anchors.top: line.bottom
        width: parent.width
        active: input.open
        sourceComponent: input.kind === "color" ? colors : choices
    }
    Component {
        id: choices
        ListView {
            height: Math.min(286, contentHeight) // Half a line shows that there is more.
            clip: true
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            model: input.control.choices
            Component.onCompleted: positionViewAtIndex(input.control.value, ListView.Contain)
            delegate: Rectangle {
                id: choice
                required property int index
                required property string modelData
                property string text: modelData
                readonly property bool chosen: input.control.value === index
                width: input.width
                height: 44
                radius: 9
                color: chosen ? Theme.accentSoft : choiceArea.pressed ? Theme.pressed : "transparent"
                Text {
                    textFormat: Text.PlainText
                    x: 20
                    width: parent.width - 28
                    anchors.verticalCenter: parent.verticalCenter
                    text: choice.text
                    elide: Text.ElideRight
                    color: choice.chosen ? Theme.accent : Theme.ink
                    font.pixelSize: 14
                }
                MouseArea {
                    id: choiceArea
                    anchors.fill: parent
                    onClicked: {
                        const wanted = choice.index
                        input.open = false
                        input.set(wanted)
                    }
                }
            }
        }
    }
    Component {
        id: colors
        Column {
            leftPadding: 4
            Grid {
                columns: 6
                Repeater {
                    model: ["#ffffff", "#e4e7eb", "#b9c0c9", "#7d8794", "#3a424d", "#0f1216",
                            "#f3ead9", "#d9c3a0", "#a67c52", "#5a3e2b", "#f7d154", "#e58a2c",
                            "#cfe3f7", "#7db3e8", "#1f6fe5", "#143a6b", "#8fd3c4", "#1c7f74",
                            "#cfe8c9", "#6bab5c", "#2f5d34", "#f3c9d2", "#c8344c", "#6d3b8c"]
                    delegate: Item {
                        id: swatch
                        required property color modelData
                        width: (input.width - 8) / 6
                        height: 42
                        Rectangle {
                            anchors.centerIn: parent
                            width: 32
                            height: 32
                            radius: 16
                            color: swatch.modelData
                            border.width: chosen ? 3 : 1
                            border.color: chosen ? Theme.accent : Theme.line
                            readonly property bool chosen: Qt.colorEqual(swatch.modelData, input.control.text || "transparent")
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: input.set(Math.round(swatch.modelData.r * 255) * 65536 + Math.round(swatch.modelData.g * 255) * 256
                                                 + Math.round(swatch.modelData.b * 255))
                        }
                    }
                }
            }
            IconButton {
                width: input.width - 8
                wide: true
                text: qsTr("Another color")
                onClicked: input.set(-1)
            }
        }
    }

    // --- A value to slide ---
    Item {
        visible: input.kind === "slider"
        anchors.fill: parent
        Text {
            textFormat: Text.PlainText
            x: 8
            y: 4
            text: input.control.label || ""
            color: Theme.ink
            font.pixelSize: 14
        }
        Item {
            id: rail
            readonly property real least: input.control.least || 0
            readonly property real most: input.control.most || 1
            readonly property real place: Math.max(0, Math.min(1, ((input.control.value || 0) - least) / (most - least)))
            x: 20
            y: 24
            width: parent.width - 40
            height: 34
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                height: 4
                radius: 2
                color: Theme.line
            }
            Rectangle { // From where it is usually, to where it is
                readonly property real usual: rail.least < 0 ? -rail.least / (rail.most - rail.least) : 0
                x: Math.min(usual, rail.place) * rail.width
                anchors.verticalCenter: parent.verticalCenter
                width: Math.abs(rail.place - usual) * rail.width
                height: 4
                color: Theme.accent
            }
            Rectangle {
                x: rail.place * rail.width - width / 2
                anchors.verticalCenter: parent.verticalCenter
                width: 24
                height: 24
                radius: 12
                color: slide.pressed ? Theme.accentSoft : "#ffffff"
                border.color: Theme.accent
                border.width: 2
            }
        }
        MouseArea {
            id: slide
            anchors.fill: rail
            anchors.leftMargin: -16
            anchors.rightMargin: -16
            enabled: input.usable
            preventStealing: true // The panel must not scroll instead.
            function follow(mouse) {
                const place = Math.max(0, Math.min(1, (mouse.x - 16) / rail.width))
                let value = Math.round(rail.least + place * (rail.most - rail.least))
                if (rail.least < 0 && Math.abs(value) < 0.02 * (rail.most - rail.least)) {
                    value = 0 // Easy to hit
                }
                input.set(value)
            }
            onPressed: function(mouse) { follow(mouse) }
            onPositionChanged: function(mouse) { follow(mouse) }
        }
    }
}
