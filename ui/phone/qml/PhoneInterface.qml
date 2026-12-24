import QtQuick
import Spark3D.Viewport 1.0
import "qrc:/spark3d/ui/tablet/qml"

// The whole interface on a phone. It has three layouts and changes between them at any moment:
//   upright: tools at the bottom, panels slide over the lower part of the model
//   on its side: tools at the right, panels beside them
//   an open foldable: the list of parts stays at the left
Rectangle {
    id: root
    color: "#ffffff"
    property string sheet: "" // "parts", "views" or "look"
    property bool partsLater: false // The note about missing parts was closed
    property bool vaultOpen: false // The page of phone.vaultPage covers the start screen
    readonly property bool unfolded: width >= 600 && height >= 480
    readonly property bool sideways: !unfolded && width > height
    readonly property bool exploded: tabletBridge.spread > 0
    readonly property var tools: [
        { id: "fit", label: qsTr("Fit"), icon: "fit" },
        { id: "views", label: qsTr("Views"), icon: "home-view" },
        { id: "parts", label: qsTr("Parts"), icon: "items" },
        { id: "measure", label: qsTr("Measure"), icon: "measure" },
        { id: "section", label: qsTr("Section"), icon: "section-view" },
        { id: "explode", label: qsTr("Explode"), icon: "explode" },
        { id: "look", label: qsTr("Look"), icon: "appearance" }
    ].filter(function(tool) { return tool.id !== "parts" || !root.unfolded })

    function use(tool) {
        if (tool === "views" || tool === "parts" || tool === "look") {
            sheet = sheet === tool ? "" : tool
            return
        }
        sheet = ""
        if (tool === "fit") {
            tabletBridge.fitAll()
        } else if (tool === "measure") {
            tabletBridge.toggleMeasure()
        } else if (tool === "section") {
            tabletBridge.toggleSection()
        } else if (tool === "explode") {
            tabletBridge.spread = exploded ? 0 : 100
        }
    }
    function isOn(tool) {
        return tool === "measure" ? tabletBridge.measure.on
             : tool === "section" ? tabletBridge.section.on
             : tool === "explode" ? exploded : sheet === tool
    }
    // One step back. False when there is none left, and the app may close.
    function goBack() {
        if (phone.busy) {
            return true
        }
        if (phone.error.length > 0) {
            phone.dismissError()
        } else if (vaultOpen) {
            // The page may have steps of its own to go back.
            const page = vaultLoader.item
            if (!page || typeof page.goBack !== "function" || !page.goBack()) {
                vaultOpen = false
            }
        } else if (!phone.opened) {
            return false
        } else if (phone.showsSheet) {
            if (phone.onlyDrawing) {
                phone.close()
            } else {
                phone.showModel()
            }
        } else if (sheet.length > 0) {
            sheet = ""
        } else if (tabletBridge.measure.on) {
            tabletBridge.toggleMeasure()
        } else if (tabletBridge.selectionKind !== "none") {
            tabletBridge.finishEdit()
        } else if (tabletBridge.section.on) {
            tabletBridge.toggleSection()
        } else if (exploded) {
            tabletBridge.spread = 0
        } else {
            phone.close()
        }
        return true
    }
    // The model fills the new shape of the screen once everything has its place.
    readonly property string layout: unfolded ? "unfolded" : sideways ? "sideways" : "upright"
    onLayoutChanged: {
        if (unfolded && sheet === "parts") {
            sheet = ""
        }
        refit.restart()
    }
    Timer {
        id: refit
        interval: 60
        onTriggered: if (phone.opened) tabletBridge.fitAll()
    }

    Connections {
        target: phone
        function onLoaded() {
            root.sheet = ""
            root.partsLater = false
            root.vaultOpen = false
        }
    }

    // --- The model ---
    Item {
        id: stage
        x: root.unfolded ? pane.width : 0
        y: topBar.height
        width: root.width - x - (root.sideways ? toolbar.width : 0)
        height: root.height - y - (root.sideways ? 0 : toolbar.height)
        clip: true

        SparkQuickVtkViewport { anchors.fill: parent }
        GestureSurface {
            anchors.fill: parent
            onTouched: root.sheet = ""
        }
        MeasureLine { anchors.fill: parent }
        Repeater {
            model: tabletBridge.handleCount
            delegate: ValueHandle {}
        }
        OrientationCube {
            objectName: "viewCube"
            anchors.right: parent.right
            anchors.margins: 8
            y: note.visible ? note.y + note.height + 4 : 8
            width: 76
            height: 76
        }

        MissingNote {
            id: note
            objectName: "missingNote"
            visible: phone.missing.length > 0 && !root.partsLater
            onLater: root.partsLater = true
        }

        // Panels of the tools that are on. They leave the model free above them, or beside them.
        Column {
            id: panels
            visible: root.sheet.length === 0
            spacing: 8
            width: root.sideways ? 296 : Math.min(stage.width - 16, 440)
            x: root.sideways ? stage.width - width - 8 : (stage.width - width) / 2
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8

            Panel {
                id: partCard
                objectName: "partCard"
                readonly property string body: tabletBridge.measure.on ? "" : tabletBridge.selectionBody
                readonly property var facts: body.length > 0 && phone.opened ? phone.facts(body) : []
                visible: body.length > 0
                width: parent.width
                height: factColumn.implicitHeight + 20
                Column {
                    id: factColumn
                    x: 14
                    y: 8
                    width: parent.width - 28
                    spacing: 5
                    Item {
                        width: parent.width
                        height: 38
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - partActions.width - 6
                            elide: Text.ElideMiddle
                            text: tabletBridge.selectionLabel
                            color: Theme.ink
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                        }
                        Row {
                            id: partActions
                            anchors.right: parent.right
                            anchors.rightMargin: -8
                            Repeater {
                                model: tabletBridge.actions
                                delegate: IconButton {
                                    required property var modelData
                                    width: 52
                                    height: 46
                                    text: modelData.label
                                    icon: modelData.icon
                                    onClicked: tabletBridge.run(modelData.id)
                                }
                            }
                            IconButton {
                                width: 42
                                height: 46
                                icon: "close"
                                Accessible.name: qsTr("Let go of the part")
                                onClicked: tabletBridge.finishEdit()
                            }
                        }
                    }
                    Repeater {
                        model: partCard.facts
                        delegate: Item {
                            id: fact
                            required property var modelData
                            width: factColumn.width
                            height: 20
                            Text {
                                textFormat: Text.PlainText
                                id: factLabel
                                text: fact.modelData.label
                                color: Theme.quiet
                                font.pixelSize: 13
                            }
                            Text {
                                textFormat: Text.PlainText
                                anchors.right: parent.right
                                width: Math.min(implicitWidth, parent.width - factLabel.width - 10)
                                elide: Text.ElideMiddle
                                text: fact.modelData.value
                                color: Theme.ink
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                            }
                        }
                    }
                }
            }
            MeasurePanel {
                visible: tabletBridge.measure.on
                width: parent.width
            }
            Panel {
                objectName: "sectionPanel"
                readonly property var section: tabletBridge.section
                visible: section.on
                width: parent.width
                height: 104
                Row {
                    x: 6
                    y: 4
                    Repeater {
                        model: [
                            { id: "side", label: qsTr("Side"), icon: "plane-yz" },
                            { id: "front", label: qsTr("Front"), icon: "plane-xz" },
                            { id: "top", label: qsTr("Top"), icon: "plane-xy" }
                        ]
                        delegate: IconButton {
                            required property var modelData
                            width: (panels.width - 12) / 5
                            text: modelData.label
                            icon: modelData.icon
                            active: tabletBridge.section.base === modelData.id
                            onClicked: tabletBridge.setSectionBase(modelData.id)
                        }
                    }
                    IconButton {
                        width: (panels.width - 12) / 5
                        text: qsTr("Flip")
                        icon: "flip-direction"
                        active: tabletBridge.section.flipped
                        onClicked: tabletBridge.flipSection()
                    }
                    IconButton {
                        width: (panels.width - 12) / 5
                        text: qsTr("Off")
                        icon: "close"
                        onClicked: tabletBridge.toggleSection()
                    }
                }
                PhoneSlider {
                    objectName: "sectionSlider"
                    x: 10
                    y: 56
                    width: parent.width - 20
                    name: qsTr("Section position")
                    low: parent.section.low
                    high: parent.section.high
                    value: parent.section.offset
                    // The section has its handle after those of the edit, and nothing is edited here.
                    onMoved: function(to) { tabletBridge.setHandleValue(0, to) }
                }
            }
            Panel {
                objectName: "explodePanel"
                visible: root.exploded
                width: parent.width
                height: 54
                Text {
                    textFormat: Text.PlainText
                    id: apart
                    x: 14
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Apart")
                    color: Theme.quiet
                    font.pixelSize: 13
                }
                PhoneSlider {
                    objectName: "explodeSlider"
                    x: apart.x + apart.width + 6
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - x - 52
                    name: qsTr("Distance between the parts")
                    low: 10
                    high: 300
                    value: tabletBridge.spread
                    onMoved: function(to) { tabletBridge.spread = to }
                    onReleased: tabletBridge.fitAll()
                }
                IconButton {
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    width: 44
                    height: 44
                    icon: "close"
                    Accessible.name: qsTr("Put the parts together")
                    onClicked: tabletBridge.spread = 0
                }
            }
        }

        Panel {
            id: sheetPanel
            objectName: "sheet"
            visible: root.sheet.length > 0
            readonly property real most: root.sideways ? stage.height - 16 : Math.min(stage.height - 16, stage.height * 0.62)
            width: panels.width
            height: Math.min(most, root.sheet === "parts" ? 96 + Theme.touch * Math.max(1, partsSheet.parts.length)
                                 : root.sheet === "views" ? viewsSheet.implicitHeight : lookSheet.implicitHeight)
            x: panels.x
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            PartsList {
                id: partsSheet
                anchors.fill: parent
                visible: root.sheet === "parts"
                onChosen: root.sheet = ""
            }
            ViewsPanel {
                id: viewsSheet
                anchors.fill: parent
                visible: root.sheet === "views"
                onChosen: root.sheet = ""
            }
            LookPanel {
                id: lookSheet
                anchors.fill: parent
                visible: root.sheet === "look"
            }
        }
    }

    // --- Around it ---
    Rectangle {
        id: pane
        objectName: "partsPane"
        visible: root.unfolded
        y: topBar.height
        width: Math.min(320, root.width * 0.4)
        height: root.height - y
        color: "#ffffff"
        PartsList { anchors.fill: parent }
        Rectangle {
            anchors.right: parent.right
            width: 1
            height: parent.height
            color: Theme.line
        }
    }
    Rectangle {
        id: topBar
        width: root.width - (root.sideways && !phone.showsSheet ? toolbar.width : 0)
        height: root.sideways ? 46 : 52
        color: "#ffffff"
        IconButton {
            id: closeButton
            objectName: "closeModel"
            x: 4
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.touch
            height: Theme.touch
            icon: "close"
            Accessible.name: qsTr("Close the model")
            onClicked: phone.close()
        }
        Text {
            textFormat: Text.PlainText
            x: closeButton.x + closeButton.width + 4
            width: (drawingButton.visible ? drawingButton.x : openButton.x) - x - 6
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideMiddle
            text: phone.title
            Accessible.role: Accessible.StaticText
            Accessible.name: text
            color: Theme.ink
            font.pixelSize: 17
            font.weight: Font.DemiBold
        }
        IconButton {
            id: drawingButton
            objectName: "drawingButton"
            visible: phone.hasDrawing && !phone.onlyDrawing
            anchors.right: openButton.left
            anchors.verticalCenter: parent.verticalCenter
            height: 42
            wide: true
            icon: phone.showsSheet ? "part" : "drawing"
            text: phone.showsSheet ? qsTr("Model") : qsTr("Drawing")
            onClicked: {
                if (phone.showsSheet) {
                    phone.showModel()
                } else {
                    root.sheet = ""
                    phone.showDrawing()
                }
            }
        }
        IconButton {
            id: openButton
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            height: 42
            wide: true
            icon: "open"
            text: qsTr("Open")
            onClicked: phone.pickFiles()
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.line
        }
    }
    Rectangle {
        id: toolbar
        objectName: "toolbar"
        visible: !phone.showsSheet
        readonly property real share: root.sideways ? height / root.tools.length : width / root.tools.length
        x: root.sideways ? root.width - width : stage.x
        y: root.sideways ? 0 : root.height - height
        width: root.sideways ? 66 : root.width - stage.x
        height: root.sideways ? root.height : 58
        color: "#ffffff"
        Repeater {
            model: root.tools
            delegate: IconButton {
                required property var modelData
                required property int index
                objectName: "tool-" + modelData.id
                width: root.sideways ? toolbar.width - 6 : Math.min(toolbar.share, 90)
                height: root.sideways ? Math.min(54, toolbar.share) : 52
                x: root.sideways ? 3 : toolbar.share * (index + 0.5) - width / 2
                y: root.sideways ? toolbar.share * (index + 0.5) - height / 2 : 3
                text: modelData.label
                icon: modelData.icon
                active: root.isOn(modelData.id)
                onClicked: root.use(modelData.id)
            }
        }
        Rectangle {
            width: root.sideways ? 1 : parent.width
            height: root.sideways ? parent.height : 1
            color: Theme.line
        }
    }

    SheetStage {
        objectName: "sheetStage"
        visible: phone.showsSheet
        y: topBar.height
        width: root.width
        height: root.height - y
        noteVisible: phone.missing.length > 0 && !root.partsLater
        onLater: root.partsLater = true
    }

    StartScreen {
        objectName: "startScreen"
        anchors.fill: parent
        visible: !phone.opened
        onVaultWanted: root.vaultOpen = true
    }
    // A page of the app that opens files from somewhere else. It ends with its signal closed().
    Loader {
        id: vaultLoader
        objectName: "vaultPage"
        anchors.fill: parent
        active: root.vaultOpen && !phone.opened
        source: phone.vaultPage
    }
    Connections {
        target: vaultLoader.item
        ignoreUnknownSignals: true
        function onClosed() { root.vaultOpen = false }
    }

    Rectangle {
        id: toast
        visible: opacity > 0.01
        opacity: 0
        anchors.horizontalCenter: parent.horizontalCenter
        y: topBar.height + 12
        width: Math.min(root.width - 32, message.implicitWidth + 36)
        height: message.height + 22
        radius: 14
        color: "#e61c2430"
        Behavior on opacity { NumberAnimation { duration: 160 } }
        Text {
            textFormat: Text.PlainText
            id: message
            anchors.centerIn: parent
            width: Math.min(implicitWidth, root.width - 68)
            text: tabletBridge.toastMessage
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: "#ffffff"
            font.pixelSize: 14
        }
        Timer {
            id: toastTimer
            interval: 2500 + 40 * tabletBridge.toastMessage.length
            onTriggered: toast.opacity = 0
        }
        Connections {
            target: tabletBridge
            function onToastShown() {
                toast.opacity = 1
                toastTimer.restart()
            }
        }
    }

    // --- In front of everything ---
    Rectangle {
        objectName: "cover"
        anchors.fill: parent
        visible: phone.busy || phone.error.length > 0
        color: "#73202833"
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: function(wheel) { wheel.accepted = true }
        }
        Panel {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 360)
            height: words.implicitHeight + 90
            color: "#ffffff"
            Text {
                textFormat: Text.PlainText
                id: words
                x: 20
                y: 20
                width: parent.width - 40
                text: phone.busy ? phone.busyText : phone.error
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                horizontalAlignment: phone.busy ? Text.AlignHCenter : Text.AlignLeft
                color: Theme.ink
                font.pixelSize: 15
            }
            Row {
                visible: phone.busy
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 24
                spacing: 10
                Repeater {
                    model: 3
                    delegate: Rectangle {
                        id: dot
                        required property int index
                        width: 12
                        height: 12
                        radius: 6
                        color: Theme.accent
                        SequentialAnimation on opacity {
                            running: phone.busy
                            loops: Animation.Infinite
                            PauseAnimation { duration: dot.index * 180 }
                            NumberAnimation { to: 0.2; duration: 360 }
                            NumberAnimation { to: 1.0; duration: 360 }
                            PauseAnimation { duration: (2 - dot.index) * 180 }
                        }
                    }
                }
            }
            IconButton {
                visible: !phone.busy
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 14
                wide: true
                strong: true
                text: qsTr("OK")
                onClicked: phone.dismissError()
            }
        }
    }
}
