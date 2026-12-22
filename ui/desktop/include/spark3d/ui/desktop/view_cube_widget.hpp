#pragma once

#include "spark3d/ui/desktop/view_settings.hpp"

#include <QPainterPath>
#include <QPolygonF>
#include <QWidget>

#include <vector>

class QPainter;

namespace spark3d::ui::desktop {

/// A cube that turns with the model, to see and change where the model is looked at from.
///
/// - Its sides, edges and corners are 26 views to click.
/// - Dragging it turns the model.
/// - Around it are a home button, a menu button and, while one side is seen squarely, arrows that
///   roll the view and triangles that lead to the sides next to it.
/// - A compass can lie below it.
///
/// It only says what the user wants. The workspace moves the camera.
class ViewCubeWidget : public QWidget {
    Q_OBJECT

public:
    explicit ViewCubeWidget(QWidget* parent = nullptr);

    void SetCameraState(const viewport::CameraState& state);
    void SetOptions(const ViewOptions& options);
    void SetDocumentView(const DocumentView& view);

    /// Where to click for a side, edge or corner. Null when it faces away.
    [[nodiscard]] QPointF PointOf(const viewport::CubeZone& zone) const;

    enum class Part {
        None,
        Zone,
        Home,
        Menu,
        RollLeft,
        RollRight,
        Neighbor, // A triangle that leads to the side next to the one in view
        Compass,
        CompassPoint, // One of N, E, S and W
    };
    /// Where to click for a part other than a zone. Null when it is not on show.
    [[nodiscard]] QPointF PointOf(Part part, int index = 0) const;

signals:
    /// Look at the model from the side that `direction` points to.
    void ViewRequested(const spark3d::kernel::Vec3& direction);
    void HomeRequested();
    /// Turn the picture by a quarter.
    void RollRequested(bool clockwise);
    void DragStarted();
    /// Turn the model with the mouse, by these angles in radians to the right and down.
    void Dragged(double right, double down);
    /// Turn the model on the spot, by this angle in radians to the right.
    void CompassDragged(double right);
    void DragFinished();
    void MenuRequested(const QPoint& globalPosition);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct Hit {
        Part part = Part::None;
        viewport::CubeZone zone{}; // Of a zone, or the side that a triangle leads to
        int index = 0;

        friend bool operator==(const Hit&, const Hit&) = default;
    };
    /// Something to click, with its outline.
    struct Target {
        Hit hit;
        QPainterPath area;
    };
    struct Side;
    struct Screen;

    [[nodiscard]] Screen MakeScreen() const;
    /// Everything that can be clicked now, topmost last.
    [[nodiscard]] std::vector<Target> Targets() const;
    [[nodiscard]] Hit HitAt(const QPointF& widgetPoint) const;
    [[nodiscard]] kernel::Vec3 CompassDirection(int index) const;
    [[nodiscard]] double Zoom() const;
    void DrawCube(QPainter& p, const Screen& screen) const;
    void DrawCompass(QPainter& p, const Screen& screen) const;
    void DrawButtons(QPainter& p) const;
    void SetHover(const Hit& hit);

    viewport::CameraState camera_{};
    ViewOptions options_{};
    DocumentView view_{};
    Hit hover_{};
    Hit pressed_{};
    QPointF pressPoint_;
    QPointF lastPoint_;
    bool dragging_ = false;
    bool mouseIsNear_ = false;
};

} // namespace spark3d::ui::desktop
