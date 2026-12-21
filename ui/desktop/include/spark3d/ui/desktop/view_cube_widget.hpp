#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <QWidget>

namespace spark3d::ui::desktop {

/// Interactive Inventor-style ViewCube navigation widget.
/// Renders a live 3D-projected cube reflecting the current camera orientation
/// and snaps to Front/Back/Left/Right/Top/Bottom/Isometric when clicked.
class ViewCubeWidget : public QWidget {
    Q_OBJECT

public:
    explicit ViewCubeWidget(QWidget* parent = nullptr);

    void SetCameraState(const viewport::CameraState& state);

signals:
    void ViewSelected(spark3d::viewport::StandardView view);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    viewport::CameraState cameraState_{};
};

} // namespace spark3d::ui::desktop
