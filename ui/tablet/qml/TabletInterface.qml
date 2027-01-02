import QtQuick
import QtQuick.Controls.Basic // The native style of Windows refuses other backgrounds
import Spark3D.Tablet 1.0

// The whole touch interface. Whatever shows the 3D model lies underneath.
Item {
    id: root
    objectName: "touchInterface"
    property string menu: ""      // The open menu on the left
    property string sidePanel: "" // "items", "history" or "appearance"
    readonly property bool sketching: tabletBridge.sketch.open
    readonly property bool drawing: tabletBridge.sheet.open
    readonly property bool rendering: tabletBridge.render.open
    readonly property bool onPage: sketching || drawing || rendering // Over the 3D view or instead of it
    readonly property bool rightSide: !onPage && !tabletBridge.panelOpen // The panel of a command goes there
    readonly property bool selecting: tabletBridge.selectionKind !== "none"
    readonly property real coveredRight: onPage ? 0 : tabletBridge.panelOpen ? 350 : sidePanel.length > 0 ? 260 + 2 * Theme.gap : 0
    onCoveredRightChanged: tabletBridge.setCoveredRight(coveredRight)

    function openMenu(name) {
        menu = menu === name ? "" : name
    }
    // Closes one thing. Returns false when nothing is open.
    function goBack() {
        if (tabletBridge.help.id !== undefined) {
            tabletBridge.hideHelp()
        } else if (keypad.visible) {
            keypad.visible = false
        } else if (menu !== "") {
            menu = ""
        } else if (sidePanel !== "" && rightSide) {
            sidePanel = ""
        } else if (tabletBridge.measure.on && !onPage) {
            tabletBridge.toggleMeasure()
        } else {
            return false
        }
        return true
    }
    readonly property string renderPanel: tabletBridge.renderPanel
    onRenderPanelChanged: keypad.visible = false
    onSidePanelChanged: keypad.visible = false
    onRightSideChanged: keypad.visible = false
    onOnPageChanged: {
        menu = ""
        keypad.visible = false
    }

    SparkPageView {
        anchors.fill: parent
        visible: root.onPage
        bridge: tabletBridge
    }

    GestureSurface {
        anchors.fill: parent
        onTouched: {
            root.menu = ""
            keypad.visible = false
        }
    }

    MeasureLine { anchors.fill: parent }
    Repeater {
        id: handles
        function ask(index) {
            const handle = tabletBridge.handles[index]
            keypad.ask(handle.name, handle.unit, handle.value,
                       function(value) { tabletBridge.typeHandleValue(index, value) })
        }
        model: tabletBridge.handleCount
        delegate: ValueHandle {
            leftEdge: selectionList.visible ? selectionList.x + selectionList.width + 8 : mainMenu.x + mainMenu.width + 8
            onTypeValue: handles.ask(index)
        }
    }
    Repeater {
        model: formArrows.count
        delegate: FormArrow {}
    }

    SketchControls {
        anchors.fill: parent
        visible: root.sketching
    }

    DrawingControls {
        anchors.fill: parent
        visible: root.drawing
    }

    Loader {
        anchors.fill: parent
        active: root.rendering
        sourceComponent: RenderControls {
            onTypeNumber: function(control) {
                keypad.ask(control.label, control.unit, control.value,
                           function(value) { tabletBridge.setRenderControl(control.id, value) })
            }
        }
    }

    // --- Top left: the document ---
    Panel {
        id: documentBar
        visible: !root.onPage
        x: Theme.gap
        y: Theme.gap
        width: fileButton.width + 8
        height: 54
        IconButton {
            id: fileButton
            anchors.centerIn: parent
            wide: true
            usable: tabletBridge.hasHost
            helpId: "tablet.file"
            width: Math.min(280, implicitWidth)
            icon: buildingsFirst ? "building" : "part"
            text: tabletBridge.title.length > 0 ? tabletBridge.title : qsTr("Model")
            active: root.menu === "File"
            onClicked: root.openMenu("File")
        }
    }

    // --- Top right: panels and the way back to the desktop interface ---
    Panel {
        id: panelBar
        visible: root.rightSide
        anchors.right: parent.right
        anchors.margins: Theme.gap
        y: Theme.gap
        width: panelRow.implicitWidth + 8
        height: 54
        Row {
            id: panelRow
            anchors.centerIn: parent
            Repeater {
                model: [
                    { id: "items", help: "tablet.items", label: qsTr("Items"), icon: "items" },
                    { id: "history", help: "tablet.history", label: qsTr("History"), icon: "history" },
                    { id: "appearance", help: "tablet.visualize", label: qsTr("Visualize"), icon: "appearance" }
                ]
                delegate: IconButton {
                    required property var modelData
                    height: 46
                    text: modelData.label
                    icon: modelData.icon
                    active: root.sidePanel === modelData.id
                    helpId: modelData.help
                    onClicked: root.sidePanel = root.sidePanel === modelData.id ? "" : modelData.id
                }
            }
            IconButton {
                visible: tabletBridge.hasHost
                height: 46
                text: qsTr("Render")
                icon: "render-picture"
                helpId: "tablet.render"
                onClicked: tabletBridge.run("tablet.render")
            }
            IconButton {
                visible: tabletBridge.hasHost && Qt.platform.os !== "android"
                height: 46
                text: qsTr("Desktop")
                icon: "desktop-tablet"
                helpId: "ui.toggle_mode"
                onClicked: tabletBridge.run("ui.toggle_mode")
            }
        }
    }

    ItemsPanel {
        visible: root.sidePanel === "items" && root.rightSide
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        anchors.top: panelBar.bottom
        anchors.topMargin: 8
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.gap
    }
    HistoryPanel {
        visible: root.sidePanel === "history" && root.rightSide
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        anchors.top: panelBar.bottom
        anchors.topMargin: 8
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.gap
        onEditValue: function(feature, parameter) {
            keypad.ask(parameter.label, parameter.unit, parameter.value, function(value) {
                tabletBridge.typeFeatureParameter(feature, parameter.name, value)
            })
        }
    }
    AppearancePanel {
        visible: root.sidePanel === "appearance" && root.rightSide
        anchors.right: parent.right
        anchors.rightMargin: Theme.gap
        anchors.top: panelBar.bottom
        anchors.topMargin: 8
    }

    OrientationCube {
        visible: root.sketching ? !tabletBridge.pageCovered : root.rightSide
        anchors.right: parent.right
        anchors.rightMargin: root.sketching ? 136 + 2 * Theme.gap : root.sidePanel.length > 0 ? 260 + 2 * Theme.gap : Theme.gap
        anchors.top: panelBar.bottom
        anchors.topMargin: 6
    }

    // --- Left: the main menu ---
    Panel {
        id: mainMenu
        objectName: "mainMenu"
        visible: !root.onPage
        x: Theme.gap
        readonly property real room: viewBar.y - documentBar.y - documentBar.height - 16
        readonly property int buttons: tabletBridge.hasHost ? (buildingsFirst ? 11 : 10) : 4
        // On a low screen, such as that of a foldable on its side, all of them fit when they are a little lower.
        readonly property int buttonHeight: Math.max(Theme.touch, Math.min(52, Math.floor((room - 9) / buttons)))
        anchors.top: documentBar.bottom
        anchors.topMargin: Math.max(8, Math.min((parent.height - documentBar.height - height) / 2 - Theme.gap, room + 8 - height))
        width: 68
        height: Math.min(room, menuColumn.implicitHeight + 8)
        Flickable {
            anchors.fill: parent
            anchors.margins: 4
            contentHeight: menuColumn.implicitHeight
            clip: true
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: menuColumn
                Repeater {
                    model: [
                        { id: "Search", help: "tablet.search", label: qsTr("Search"), icon: "search" },
                        { id: "Building", help: "tablet.building", label: qsTr("Building"), icon: "building", host: true, buildings: true },
                        { id: "Sketch", help: "tablet.sketch", label: qsTr("Sketch"), icon: "sketch", host: true },
                        { id: "Insert", help: "tablet.add", label: qsTr("Add"), icon: "insert" },
                        { id: "Construct", help: "tablet.construct", label: qsTr("Construct"), icon: "construct", host: true },
                        { id: "Transform", help: "tablet.transform", label: qsTr("Transform"), icon: "transform", host: true },
                        { id: "Tools", help: "tablet.tools", label: qsTr("Tools"), icon: "tools", host: true },
                        { id: "Drawing", help: "tablet.drawing", label: qsTr("Drawing"), icon: "new-drawing", host: true },
                        { id: "More", help: "tablet.more", label: qsTr("More"), icon: "more", host: true }
                    ]
                    delegate: IconButton {
                        required property var modelData
                        height: mainMenu.buttonHeight
                        visible: (modelData.host !== true || tabletBridge.hasHost) && (modelData.buildings !== true || buildingsFirst)
                        text: modelData.label
                        icon: modelData.icon
                        active: root.menu === modelData.id
                        helpId: modelData.help
                        onClicked: {
                            if (modelData.id === "Drawing") {
                                root.menu = ""
                                tabletBridge.run("tablet.drawing")
                            } else {
                                root.openMenu(modelData.id)
                            }
                        }
                    }
                }
                Rectangle { width: 60; height: 1; color: Theme.line }
                IconButton {
                    height: mainMenu.buttonHeight
                    text: qsTr("Undo")
                    icon: "undo"
                    helpId: "edit.undo"
                    usable: tabletBridge.canUndo
                    onClicked: tabletBridge.undo()
                }
                IconButton {
                    height: mainMenu.buttonHeight
                    text: qsTr("Redo")
                    icon: "redo"
                    helpId: "edit.redo"
                    usable: tabletBridge.canRedo
                    onClicked: tabletBridge.redo()
                }
            }
        }
    }

    // --- Bottom left: the view ---
    Panel {
        id: viewBar
        objectName: "viewBar"
        visible: !root.onPage
        x: Theme.gap
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.gap
        width: viewRow.implicitWidth + 8
        height: 54
        Row {
            id: viewRow
            anchors.centerIn: parent
            IconButton { height: 46; text: qsTr("Fit"); icon: "fit"; helpId: "view.fit_all"; onClicked: tabletBridge.fitAll() }
            IconButton { height: 46; text: qsTr("Home"); icon: "home-view"; helpId: "view.iso"; onClicked: tabletBridge.setView("home") }
            IconButton {
                height: 46
                text: qsTr("Measure")
                helpId: "measureButton"
                icon: "measure"
                active: tabletBridge.measure.on
                onClicked: tabletBridge.toggleMeasure()
            }
            IconButton {
                height: 46
                text: qsTr("Section")
                helpId: "sectionButton"
                icon: "section-view"
                active: tabletBridge.section.on
                onClicked: tabletBridge.toggleSection()
            }
            IconButton {
                height: 46
                visible: tabletBridge.hasHidden
                text: qsTr("Show all")
                icon: "show"
                helpId: "tablet.show_all"
                active: true
                onClicked: tabletBridge.showAll()
            }
        }
    }

    SectionPanel {
        id: sectionPanel
        visible: tabletBridge.section.on && !root.onPage
        x: Math.min(viewBar.x + viewBar.width + 8, root.width - width - Theme.gap)
        // Above the view buttons where the screen is too narrow for both
        y: viewBar.x + viewBar.width + 8 + width + Theme.gap > root.width ? viewBar.y - height - 8 : viewBar.y
        onTypeOffset: handles.ask(tabletBridge.handleCount - 1)
    }
    MeasurePanel {
        visible: tabletBridge.measure.on && !root.onPage
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: documentBar.bottom
        anchors.topMargin: 8
    }

    // --- What fits the selection, beside the main menu ---
    CommandList {
        id: selectionList
        visible: root.selecting && root.menu === "" && !root.onPage && !tabletBridge.panelOpen && !tabletBridge.measure.on
        anchors.left: mainMenu.right
        anchors.leftMargin: 8
        anchors.verticalCenter: mainMenu.verticalCenter
        maximumHeight: root.height - 160
        width: 184
        title: tabletBridge.selectionLabel
        groups: [{ title: "", commands: tabletBridge.actions }]
        onChosen: function(command) { tabletBridge.run(command) }
        onClosed: tabletBridge.finishEdit()
        Text {
            textFormat: Text.PlainText
            visible: text.length > 0
            leftPadding: 8
            bottomPadding: 6
            text: tabletBridge.selectionSize
            color: Theme.quiet
            font.pixelSize: 12
        }
    }

    // --- Open menus ---
    CommandList {
        id: menuList
        visible: root.menu !== "" && root.menu !== "Search"
        x: root.menu === "File" ? Theme.gap : mainMenu.x + mainMenu.width + 8
        y: root.menu === "File" ? documentBar.y + documentBar.height + 8
                                : Math.max(documentBar.y + documentBar.height + 8, (root.height - height) / 2)
        maximumHeight: root.height - 90
        groups: root.menu === "File" ? [
            { title: "", commands: (buildingsFirst ? [{ id: "file.new_building", label: qsTr("New Building"), icon: "building" }] : []).concat([
                { id: "file.new", label: qsTr("New Part"), icon: "new" },
                { id: "file.new_assembly", label: qsTr("New Assembly"), icon: "new-assembly" },
                { id: "file.open", label: qsTr("Open"), icon: "open" },
                { id: "file.import", label: qsTr("Import into this document"), icon: "import-model" },
                { id: "file.save", label: qsTr("Save"), icon: "save" },
                { id: "file.save_as", label: qsTr("Save as"), icon: "save-as" }
            ]) }
        ].concat(tabletBridge.menu("File"), [
            { title: qsTr("Export"), commands: [
                { id: "file.export_step", label: qsTr("STEP"), icon: "export-step" },
                { id: "file.export_stl", label: qsTr("STL"), icon: "export-stl" },
                { id: "file.export", label: qsTr("Other formats"), icon: "export" }
            ] },
            { title: qsTr("Help"), commands: [
                { id: "help.manual", label: qsTr("Manual"), icon: "help" },
                { id: "help.about", label: qsTr("About %1").arg(programName), icon: "about" }
            ] }
        ]) : root.menu === "" ? [] : tabletBridge.menu(root.menu)
        onChosen: function(command) {
            root.menu = ""
            tabletBridge.run(command)
        }
    }
    CommandList {
        visible: root.menu === "Search"
        x: mainMenu.x + mainMenu.width + 8
        y: documentBar.y + documentBar.height + 8
        maximumHeight: root.height - 90
        width: 260
        groups: visible ? [{ title: "", commands: tabletBridge.search(searchField.displayText) }] : []
        onVisibleChanged: {
            if (visible) {
                searchField.text = ""
                searchField.forceActiveFocus()
            } else {
                searchField.focus = false // Or the next tap would open the keyboard for it again.
            }
        }
        onChosen: function(command) {
            // First, because it looks whether the keyboard is open. Closing the menu closes the keyboard.
            tabletBridge.run(command)
            root.menu = ""
        }
        TextField {
            id: searchField
            objectName: "commandSearch"
            width: parent.width
            height: Theme.touch
            placeholderText: qsTr("Search commands")
            inputMethodHints: Qt.ImhNoPredictiveText // The keyboard holds back a word that is not finished, and displayText has it already.
            // The desktop's dark theme must not reach the tablet
            color: Theme.ink
            placeholderTextColor: Theme.quiet
            background: Rectangle {
                radius: 8
                color: Theme.panel
                border.color: searchField.activeFocus ? Theme.accent : Theme.line
            }
        }
    }

    Keypad {
        id: keypad
        objectName: "keypad"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.gap
        anchors.rightMargin: root.rendering ? 300 + 2 * Theme.gap : root.sidePanel.length > 0 ? 260 + 2 * Theme.gap : Theme.gap
    }

    HelpCard { anchors.fill: parent }

    // --- Messages ---
    Rectangle {
        id: toast
        visible: opacity > 0.01
        opacity: 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: sectionPanel.visible ? root.height - sectionPanel.y + 10
                              : root.drawing && tabletBridge.sheet.sheets.length > 1 ? 76 : 24
        width: Math.min(root.width - 48, message.implicitWidth + 36)
        height: message.height + 22
        radius: 14
        color: "#e61c2430"
        Behavior on opacity { NumberAnimation { duration: 160 } }
        Text {
            textFormat: Text.PlainText
            id: message
            anchors.centerIn: parent
            width: Math.min(implicitWidth, root.width - 84)
            text: tabletBridge.toastMessage
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: "#ffffff"
            font.pixelSize: 13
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
}
