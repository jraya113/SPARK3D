#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QImage>
#include <QMarginsF>
#include <QWidget>

#include <optional>
#include <vector>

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
    /// The tablet shows the canvas through PaintCopy, and covers its margins.
    void SetByTouch(bool on);
    void SetMargins(const QMarginsF& margins);
    /// Draws the canvas at this size, also while it is hidden.
    void PaintCopy(QPainter& painter, const QSize& wanted);
    /// Selects what is at this place. With `add`, what was selected stays so.
    void Tap(const QPointF& at, bool add = false);
    /// Turns the camera for a drag of this many pixels.
    void TurnBy(const QPointF& by);
    /// Where the picture is, in the canvas.
    [[nodiscard]] QRectF PictureRect() const;

    void ShowPicture(const QImage& picture);
    [[nodiscard]] const QImage& Shown() const noexcept { return picture_; }
    /// Lies over the picture and marks what is selected.
    void ShowMark(const QImage& mark);

    /// A lamp as it is drawn over the picture.
    struct LampMark {
        kernel::Vec3 position;
        kernel::Vec3 target;
        QColor color;
        bool spot = false;
        bool on = true;
        bool selected = false;
    };
    /// Lamps can be selected and dragged. An empty list hides them.
    void ShowLamps(std::vector<LampMark> lamps);
    /// Where a point of the model is on the canvas. Empty for one behind the camera.
    [[nodiscard]] std::optional<QPointF> PlaceOf(const kernel::Vec3& point) const;

signals:
    /// A lamp was clicked or is about to be dragged. The number counts from 0.
    void LampPicked(int lamp);
    void LampDragged(int lamp, const spark3d::kernel::Vec3& position);
    /// The target of a lamp is dragged to this place of the picture, or to `aside` where there is nothing.
    void LampAimed(int lamp, double x, double y, const spark3d::kernel::Vec3& aside);
    void CameraChanged();
    /// A click on the picture. `x` and `y` run from 0 to 1, from the top left.
    /// `add` is true while Ctrl or Shift is held.
    void Clicked(double x, double y, bool add = false);
    void Resized();
    void Redrawn();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void Paint(QPainter& painter);
    void PaintLamps(QPainter& painter) const;
    struct Grip {
        int lamp = -1;
        bool target = false;
    };
    [[nodiscard]] Grip GripAt(const QPointF& at) const;
    /// The point that a drag to `at` makes of `point`, at the same distance from the camera.
    [[nodiscard]] kernel::Vec3 Dragged(const kernel::Vec3& point, const QPointF& at) const;

    viewport::CameraState camera_;
    double aspect_ = 0.0;
    bool byTouch_ = false;
    QMarginsF margins_;
    QImage picture_;
    QImage mark_;
    QPointF pressedAt_;
    QPointF lastAt_;
    bool dragged_ = false;
    std::vector<LampMark> lamps_;
    Grip grip_;
    QPointF gripOffset_; // From the pointer to the middle of what it drags
};

} // namespace spark3d::ui::desktop
