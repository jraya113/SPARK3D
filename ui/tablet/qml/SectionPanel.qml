import QtQuick

// Where the section view cuts the model open. The arrow on the model moves the plane as well.
Panel {
    id: panel
    readonly property var section: tabletBridge.section
    signal typeOffset()
    width: row.implicitWidth + 12
    height: 54

    Row {
        id: row
        anchors.centerIn: parent
        Repeater {
            model: [
                { id: "side", label: qsTr("Side"), icon: "plane-yz" },
                { id: "front", label: qsTr("Front"), icon: "plane-xz" },
                { id: "top", label: qsTr("Top"), icon: "plane-xy" },
                { id: "face", label: qsTr("On face"), icon: "face" }
            ]
            delegate: IconButton {
                required property var modelData
                height: 46
                text: modelData.label
                icon: modelData.icon
                helpId: "tablet.section_plane"
                active: panel.section.base === modelData.id
                onClicked: tabletBridge.setSectionBase(modelData.id)
            }
        }
        IconButton {
            height: 46
            text: qsTr("Flip")
            icon: "flip-direction"
            helpId: "tablet.section_flip"
            active: panel.section.flipped
            onClicked: tabletBridge.flipSection()
        }
        IconButton {
            height: 46
            width: Math.max(76, implicitWidth)
            wide: true
            helpId: "tablet.section_position"
            text: panel.section.text
            onClicked: panel.typeOffset()
        }
        IconButton {
            width: 40
            height: 46
            icon: "close"
            helpId: "sectionButton"
            Accessible.name: qsTr("Show the whole model")
            onClicked: tabletBridge.toggleSection()
        }
    }
}
