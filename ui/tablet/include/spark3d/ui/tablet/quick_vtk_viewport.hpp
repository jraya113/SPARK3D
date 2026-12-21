#pragma once

#include <QQuickVTKItem.h>

namespace spark3d::ui::tablet {

/// Touch-native VTK Qt Quick item used on Android (and optionally desktop tablet mode).
/// Configures vtkInteractorStyleMultiTouchCamera for pinch-to-zoom, two-finger pan,
/// and one-finger orbit inside a GLES/OpenGL2 Qt Quick scene graph.
class QuickVtkViewport : public QQuickVTKItem {
    Q_OBJECT

public:
    explicit QuickVtkViewport(QQuickItem* parent = nullptr);

    vtkUserData initializeVTK(vtkRenderWindow* renderWindow) override;

    Q_INVOKABLE void resetIsometricCamera();
    Q_INVOKABLE void clearScene();
};

} // namespace spark3d::ui::tablet
