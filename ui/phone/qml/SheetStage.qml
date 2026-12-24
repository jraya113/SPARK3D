import QtQuick
import Spark3D.Phone 1.0
import "qrc:/spark3d/ui/tablet/qml"

// A sheet of a drawing, with the bar that goes through the sheets.
//   One finger moves it, two enlarge it, a double tap goes near and back.
Item {
    id: stage
    property alias noteVisible: note.visible
    signal later()

    SheetView {
        id: view
        objectName: "sheetView"
        width: parent.width
        height: parent.height - bar.height
        model: phone
        clip: true
        Accessible.role: Accessible.Graphic
        Accessible.name: sheetName.text

        // The model lies underneath, and must not feel these touches.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            property point last
            onPressed: function(mouse) { last = Qt.point(mouse.x, mouse.y) }
            onPositionChanged: function(mouse) {
                view.move(mouse.x - last.x, mouse.y - last.y)
                last = Qt.point(mouse.x, mouse.y)
            }
            onDoubleClicked: function(mouse) { view.toggleZoom(mouse.x, mouse.y) }
            onWheel: function(wheel) { view.enlarge(Math.pow(1.0015, wheel.angleDelta.y), wheel.x, wheel.y) }
        }
        PinchHandler {
            target: null
            minimumPointCount: 2
            maximumPointCount: 2
            grabPermissions: PointerHandler.CanTakeOverFromAnything
            onScaleChanged: function(delta) { view.enlarge(delta, centroid.position.x, centroid.position.y) }
            onTranslationChanged: function(delta) { view.move(delta.x, delta.y) }
        }
        MissingNote {
            id: note
            objectName: "missingSheetNote"
            onLater: stage.later()
        }
    }
    Rectangle {
        id: bar
        objectName: "sheetBar"
        readonly property bool several: phone.sheets.length > 1
        y: parent.height - height
        width: parent.width
        height: 56
        color: "#ffffff"
        MouseArea { anchors.fill: parent }
        IconButton {
            id: fitButton
            objectName: "sheetFit"
            x: 4
            y: 2
            text: qsTr("Fit")
            icon: "fit"
            onClicked: view.fit()
        }
        Text {
            textFormat: Text.PlainText
            id: sheetName
            objectName: "sheetName"
            anchors.verticalCenter: parent.verticalCenter
            x: fitButton.x + fitButton.width + 6
            width: (bar.several ? previous.x : parent.width) - x - 6
            elide: Text.ElideRight
            text: phone.sheet < phone.sheets.length ? phone.sheets[phone.sheet] : ""
            color: Theme.ink
            font.pixelSize: 14
        }
        IconButton {
            id: previous
            objectName: "sheetPrevious"
            visible: bar.several
            usable: phone.sheet > 0
            anchors.right: next.left
            anchors.verticalCenter: parent.verticalCenter
            wide: true
            text: qsTr("Previous")
            onClicked: phone.showSheet(phone.sheet - 1)
        }
        IconButton {
            id: next
            objectName: "sheetNext"
            visible: bar.several
            usable: phone.sheet < phone.sheets.length - 1
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            wide: true
            text: qsTr("Next")
            onClicked: phone.showSheet(phone.sheet + 1)
        }
        Rectangle {
            width: parent.width
            height: 1
            color: Theme.line
        }
    }
}
