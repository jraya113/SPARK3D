import QtQuick
import QtQuick.Controls.Basic // As in the tablet interface
import "qrc:/spark3d/ui/tablet/qml"

// Finds a model or a drawing in a vault, on a Spark Vault server or in Google Drive, for looking only. `vault` is a VaultViewer.
Rectangle {
    id: page
    signal closed()
    property alias corner: corner.sourceComponent // At the right end of the bar
    property bool isProgram: false // The page is the whole program, so there is nothing before its first step.
    readonly property bool atStart: vault.step !== "files" && vault.step !== "code" && vault.step !== "vaults"
    color: Theme.page

    // What the back gesture does. False when the page itself should go.
    function goBack() {
        if (vault.step === "files" && !vault.top) {
            vault.goUp()
            find.forget()
            return true
        }
        if (vault.step === "code" || vault.step === "vaults") {
            vault.leave()
            return true
        }
        return false
    }

    component Field: TextField {
        width: parent ? parent.width : 200
        height: 50
        leftPadding: 14
        font.pixelSize: 16
        color: Theme.ink
        placeholderTextColor: Theme.quiet
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
        background: Rectangle {
            radius: Theme.radius
            color: Theme.field
            border.color: parent.activeFocus ? Theme.accent : Theme.line
        }
    }
    component Words: Text {
        width: parent ? parent.width : 200
        textFormat: Text.PlainText
        wrapMode: Text.WordWrap
        color: Theme.ink
        font.pixelSize: 15
    }

    MouseArea { anchors.fill: parent } // What lies underneath gets no touches.

    Item {
        id: bar
        width: Math.min(parent.width - 24, 560)
        height: 60
        anchors.horizontalCenter: parent.horizontalCenter
        IconButton {
            id: back
            objectName: "vaultBack"
            anchors.verticalCenter: parent.verticalCenter
            visible: !page.isProgram || !(page.atStart || (vault.step === "files" && vault.top))
            wide: true
            text: qsTr("Back")
            onClicked: if (!page.goBack()) page.closed()
        }
        Words {
            objectName: "vaultTitle"
            anchors.left: back.visible ? back.right : parent.left
            anchors.leftMargin: 8
            anchors.right: out.visible ? out.left : corner.left
            anchors.verticalCenter: parent.verticalCenter
            wrapMode: Text.NoWrap
            elide: Text.ElideRight
            font.pixelSize: 18
            font.weight: Font.DemiBold
            text: vault.step === "files" ? vault.title : page.isProgram ? qsTr("Spark Vault") : qsTr("Open from Spark Vault")
        }
        IconButton {
            id: out
            objectName: "vaultSignOut"
            visible: vault.step === "files"
            anchors.right: corner.left
            anchors.verticalCenter: parent.verticalCenter
            wide: true
            text: qsTr("Sign Out")
            onClicked: vault.drive ? vault.signOutOfGoogle() : vault.leave()
        }
        Loader {
            id: corner
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    // A message, and what is being done
    Column {
        id: notes
        anchors.top: bar.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        width: bar.width
        spacing: 8
        Words {
            objectName: "vaultError"
            visible: vault.error.length > 0
            text: vault.error
            color: Theme.problem
            bottomPadding: 8
        }
        Rectangle {
            width: parent.width
            height: 3
            radius: 2
            color: vault.busy ? Theme.accentSoft : "transparent"
            Rectangle {
                visible: vault.busy
                width: parent.width / 4
                height: parent.height
                radius: 2
                color: Theme.accent
                NumberAnimation on x {
                    running: vault.busy
                    loops: Animation.Infinite
                    from: 0
                    to: notes.width * 3 / 4
                    duration: 900
                    easing.type: Easing.InOutSine
                }
            }
        }
    }

    Flickable {
        visible: vault.step === "signin"
        anchors { top: notes.bottom; bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
        width: bar.width
        contentHeight: form.height + 24
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Column {
            id: form
            width: parent.width
            spacing: 12
            topPadding: 8
            Row {
                width: parent.width
                spacing: 10
                visible: vault.hasDrive
                IconButton {
                    objectName: "vaultOnServer"
                    width: (parent.width - 10) / 2
                    height: 48
                    wide: true
                    strong: !vault.drive
                    border.color: Theme.line
                    text: qsTr("Spark Vault server")
                    onClicked: vault.drive = false
                }
                IconButton {
                    objectName: "vaultInDrive"
                    width: (parent.width - 10) / 2
                    height: 48
                    wide: true
                    strong: vault.drive
                    border.color: Theme.line
                    text: qsTr("Google Drive")
                    onClicked: vault.drive = true
                }
            }
            Words {
                visible: vault.drive
                color: Theme.quiet
                text: qsTr("Look at the models and drawings in the vault in your Google Drive. Use the same Google account as on your computer. The user manual says how to get the client file for phones and tablets.")
            }
            IconButton {
                objectName: "vaultClientFile"
                visible: vault.drive
                width: parent.width
                height: 52
                wide: true
                color: Theme.field
                border.color: Theme.line
                usable: !vault.busy
                text: vault.hasClient ? qsTr("Change the Google Client File") : qsTr("Choose the Google Client File")
                onClicked: vault.pickClientFile()
            }
            IconButton {
                objectName: "vaultConnectDrive"
                visible: vault.drive
                width: parent.width
                height: 52
                wide: true
                strong: true
                usable: !vault.busy
                text: qsTr("Connect")
                onClicked: vault.connectToDrive()
            }
            Words {
                visible: !vault.drive
                color: Theme.quiet
                text: qsTr("Look at the models and drawings in the vault of your Spark Vault server. This device has to be in the same network, or in its VPN.")
            }
            Field {
                id: server
                objectName: "vaultServer"
                visible: !vault.drive
                placeholderText: qsTr("Address, such as 192.168.1.20")
                text: vault.server
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                onAccepted: user.forceActiveFocus()
            }
            Field {
                id: user
                objectName: "vaultUser"
                visible: !vault.drive
                placeholderText: qsTr("User name")
                text: vault.user
                onAccepted: password.forceActiveFocus()
            }
            Field {
                id: password
                objectName: "vaultPassword"
                visible: !vault.drive
                placeholderText: qsTr("Password")
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                onAccepted: go.clicked()
            }
            IconButton {
                id: go
                objectName: "vaultConnect"
                visible: !vault.drive
                width: parent.width
                height: 52
                wide: true
                strong: true
                usable: !vault.busy
                text: qsTr("Connect")
                onClicked: {
                    Qt.inputMethod.hide()
                    vault.connectTo(server.text, user.text, password.text)
                    password.clear()
                }
            }
        }
    }

    Column {
        visible: vault.step === "code"
        anchors { top: notes.bottom; horizontalCenter: parent.horizontalCenter }
        width: bar.width
        spacing: 16
        topPadding: 8
        Words {
            text: qsTr("Google wants to know that it is you. Open its page, sign in, and give this code. It is on the clipboard too.")
        }
        Rectangle {
            width: parent.width
            height: 84
            radius: Theme.radius
            color: Theme.field
            border.color: Theme.line
            Words {
                objectName: "vaultCode"
                anchors.verticalCenter: parent.verticalCenter
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 30
                font.weight: Font.DemiBold
                text: vault.code
            }
        }
        IconButton {
            objectName: "vaultCodePage"
            width: parent.width
            height: 52
            wide: true
            strong: true
            text: qsTr("Open Google's Page")
            onClicked: vault.openCodePage()
        }
        Words {
            color: Theme.quiet
            text: qsTr("Or type %1 into the browser of another device. Then come back here. The app goes on by itself.").arg(vault.codePage)
        }
    }

    Column {
        visible: vault.step === "vaults"
        anchors { top: notes.bottom; horizontalCenter: parent.horizontalCenter }
        width: bar.width
        spacing: 12
        topPadding: 8
        Words { text: qsTr("Which vault do you want to open?") }
        Repeater {
            model: vault.vaults
            IconButton {
                required property int index
                required property string modelData
                objectName: "vault " + index
                width: parent.width
                height: 52
                wide: true
                color: Theme.field
                border.color: Theme.line
                usable: !vault.busy
                text: modelData
                onClicked: vault.chooseVault(index)
            }
        }
    }

    Flickable {
        visible: vault.step === "fingerprint"
        anchors { top: notes.bottom; bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
        width: bar.width
        contentHeight: question.height + 24
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Column {
            id: question
            width: parent.width
            spacing: 14
            topPadding: 8
            Words {
                font.pixelSize: 19
                font.weight: Font.DemiBold
                color: vault.changedServer ? Theme.problem : Theme.ink
                text: vault.changedServer ? qsTr("This is not the server that you used before.") : qsTr("Is this the right server?")
            }
            Words {
                text: vault.changedServer
                      ? qsTr("%1 shows another fingerprint than before. Someone may be between you and the server, or it was set up again. Go on only if you know why.").arg(vault.server)
                      : qsTr("%1 shows this fingerprint. Compare it with the one under Server Info on a computer that is connected, or ask whoever runs the server.").arg(vault.server)
            }
            Rectangle {
                width: parent.width
                height: fingerprintLabel.height + 24
                radius: Theme.radius
                color: Theme.field
                border.color: Theme.line
                Words {
                    id: fingerprintLabel
                    objectName: "vaultFingerprint"
                    x: 14
                    y: 12
                    width: parent.width - 28
                    font.family: "monospace"
                    font.weight: Font.Medium // The usual one is hair-thin on some phones.
                    text: vault.fingerprint
                }
            }
            Row {
                width: parent.width
                spacing: 10
                IconButton {
                    objectName: "vaultTrust"
                    width: (parent.width - 10) / 2
                    height: 52
                    wide: true
                    strong: true
                    text: qsTr("Trust This Server")
                    onClicked: vault.trust()
                }
                IconButton {
                    width: (parent.width - 10) / 2
                    height: 52
                    wide: true
                    color: Theme.field
                    border.color: Theme.line
                    text: qsTr("Cancel")
                    onClicked: vault.leave()
                }
            }
        }
    }

    Item {
        readonly property bool isOpen: vault.step === "files"
        visible: isOpen
        onIsOpenChanged: if (!isOpen) find.forget() // The next visit starts with all files.
        anchors { top: notes.bottom; bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
        width: bar.width
        Field {
            id: find
            objectName: "vaultSearch"
            placeholderText: qsTr("Search the vault")
            inputMethodHints: Qt.ImhNoPredictiveText
            /// What the list shows. The keyboard holds back a word that is not finished, and displayText has it already.
            property string searched: ""
            function look(again) {
                if (vault.busy) {
                    soon.restart()
                } else if (parent.isOpen && (again || displayText.trim() !== searched)) {
                    searched = displayText.trim()
                    vault.search(searched)
                }
            }
            function forget() {
                clear()
                searched = ""
            }
            onAccepted: look(true)
            onDisplayTextChanged: soon.restart()
            onPreeditTextChanged: soon.restart()
        }
        Timer {
            id: soon
            interval: 400
            onTriggered: find.look(false)
        }
        Words {
            id: place
            objectName: "vaultPlace"
            anchors.top: find.bottom
            anchors.topMargin: 10
            visible: text.length > 0
            wrapMode: Text.NoWrap
            elide: Text.ElideMiddle
            color: Theme.quiet
            text: vault.place
        }
        ListView {
            id: list
            objectName: "vaultEntries"
            anchors { top: place.visible ? place.bottom : find.bottom; topMargin: 10; bottom: parent.bottom; left: parent.left; right: parent.right }
            clip: true
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            model: vault.entries
            footer: Words {
                visible: list.count === 0 && !vault.busy
                height: visible ? implicitHeight + 24 : 12
                horizontalAlignment: Text.AlignHCenter
                topPadding: 24
                color: Theme.quiet
                text: qsTr("Nothing here")
            }
            delegate: Rectangle {
                id: row
                required property var modelData
                objectName: "entry " + modelData.name
                width: list.width
                height: 64
                radius: Theme.radius
                opacity: modelData.canOpen ? 1.0 : 0.5
                color: area.pressed ? Theme.pressed : Theme.field
                border.color: Theme.line
                Accessible.role: Accessible.Button
                Accessible.name: modelData.name
                MouseArea {
                    id: area
                    anchors.fill: parent
                    enabled: row.modelData.canOpen && !vault.busy
                    onClicked: row.modelData.folder ? vault.openFolder(row.modelData.id) : vault.openFile(row.modelData.id)
                }
                Image {
                    id: picture
                    objectName: "picture"
                    x: 8
                    width: 48
                    height: 48
                    anchors.verticalCenter: parent.verticalCenter
                    fillMode: Image.PreserveAspectFit
                    source: vault.pictures[row.modelData.content] ?? ""
                }
                CommandIcon {
                    visible: picture.status !== Image.Ready
                    x: 20
                    anchors.verticalCenter: parent.verticalCenter
                    name: row.modelData.folder ? "folder" : /\.(sparkd|spark3ddraw)$/i.test(row.modelData.name) ? "drawing" : "part"
                }
                Words {
                    x: 64
                    y: 12
                    width: parent.width - x - 14
                    wrapMode: Text.NoWrap
                    elide: Text.ElideMiddle
                    font.pixelSize: 16
                    text: row.modelData.name
                }
                Words {
                    x: 64
                    y: 36
                    width: parent.width - x - 14
                    wrapMode: Text.NoWrap
                    elide: Text.ElideRight
                    color: Theme.quiet
                    font.pixelSize: 12
                    text: row.modelData.detail
                }
            }
        }
    }
}
