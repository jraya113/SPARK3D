#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QImage>
#include <QWidget>

namespace spark3d::ui::desktop {

/// Shows the picture that is being made, and moves its camera.
class RenderCanvas final : public QWidget {
    Q_OBJECT

public:
    explicit RenderCanvas(QWidget* parent);

    [[nodiscard]] const viewport::CameraState& Camera() const noexcept { return camera_; }
    void SetCamera(const viewport::CameraState& camera);
    /// Places the camera so that all of `box` can be seen, without turning it.
    void Fit(const kernel::BoundingBox& box);
    /// Turns the camera around what it looks at, and keeps the vertical upright.
    void OrbitBy(double azimuthDegrees, double elevationDegrees);
    /// Moves the camera so that the model follows a drag of this many pixels.
    void PanBy(double dx, double dy);
    /// A factor below 1 comes closer. The point below `at` stays where it is.
    void ZoomAt(const QPointF& at, double factor);

    /// Width divided by height of the picture. Zero fills the whole canvas.
    void SetAspect(double aspect);
    /// Where the picture is, in the canvas.
    [[nodiscard]] QRectF PictureRect() const;

    void ShowPicture(const QImage& picture);
    [[nodiscard]] const QImage& Shown() const noexcept { return picture_; }
    /// Lies over the picture and marks what is selected.
    void ShowMark(const QImage& mark);

signals:
    void CameraChanged();
    /// A click on the picture. `x` and `y` run from 0 to 1, from the top left.
    void Clicked(double x, double y);
    void Resized();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    viewport::CameraState camera_;
    double aspect_ = 0.0;
    QImage picture_;
    QImage mark_;
    QPointF pressedAt_;
    QPointF lastAt_;
    bool dragged_ = false;
};

} // namespace spark3d::ui::desktop
