import QtQuick
import Spark3D.Viewport 1.0

// The touch interface above a 3D view that Qt Quick draws itself, as Android needs.
Item {
    SparkQuickVtkViewport { anchors.fill: parent }
    TabletInterface { anchors.fill: parent }
}
