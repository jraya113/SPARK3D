#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <QPolygonF>
#include <QWidget>

#include <vector>

namespace spark3d::ui::desktop {

/// Real 3D-projected Autodesk Inventor-style ViewCube navigation widget.
/// Rotates live with CameraState, shades visible faces, supports hover highlighting,
/// clicking any face snaps to Front/Back/Left/Right/Top/Bottom, and clicking the
/// Home icon snaps to Isometric.
class ViewCubeWidget : public QWidget {
    Q_OBJECT

public:
    explicit ViewCubeWidget(QWidget* parent = nullptr);

    void SetCameraState(const viewport::CameraState& state);

signals:
    void ViewSelected(spark3d::viewport::StandardView view);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct ProjectedFace {
        QPolygonF poly;
        QString label;
        viewport::StandardView view;
        double depth = 0.0;
        double shade = 1.0;
    };

    [[nodiscard]] std::vector<ProjectedFace> ComputeVisibleFaces() const;
    [[nodiscard]] QRectF HomeButtonRect() const noexcept;

    viewport::CameraState cameraState_{};
    int hoveredFaceIdx_ = -1;
    bool homeHovered_ = false;
};

} // namespace spark3d::ui::desktop
