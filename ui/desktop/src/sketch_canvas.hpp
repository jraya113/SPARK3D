#pragma once

#include "spark3d/sketch/sketch_editor.hpp"

#include <QPointF>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QPainter;
class QPainterPath;

namespace spark3d::ui::desktop {

/// The flat drawing area shown in place of the 3D view while a sketch is open. It turns clicks
/// into edits of a SketchEditor, which keeps the geometry in line with its constraints.
class SketchCanvas final : public QWidget {
    Q_OBJECT

public:
    enum class Tool {
        Select,
        Line,
        Circle,
        Arc,
        ArcThrough,
        Rect,
        Polygon,
        Slot,
        Ellipse,
        Spline,
        Point,
        Text,
        Project,
        Trim,
        Extend,
        Split,
        Fillet,
        Chamfer
    };

    explicit SketchCanvas(QWidget* parent = nullptr);

    /// Opens a sketch. `model` holds the edges of the bodies, shown as a backdrop to project from.
    void Open(document::SketchData sketch, std::vector<sketch::ProjectedEdge2D> model);

    [[nodiscard]] sketch::SketchEditor& Editor() { return editor_; }
    [[nodiscard]] const sketch::SketchEditor& Editor() const { return editor_; }
    /// Call after changing the editor from outside.
    void AfterEdit();

    void SetTool(Tool tool);
    [[nodiscard]] Tool CurrentTool() const { return tool_; }
    /// Stops the running tool or clears the selection. False when there was nothing to stop.
    bool CancelTool();

    /// New lines become construction lines while this is on.
    void SetConstructionMode(bool on) { construction_ = on; }
    [[nodiscard]] bool ConstructionMode() const { return construction_; }

    /// The number of sides that the polygon tool draws.
    void SetPolygonSides(int sides) { sides_ = sides; }
    [[nodiscard]] int PolygonSides() const { return sides_; }
    /// The radius of the fillet tool, or the distance of the chamfer tool.
    void SetCornerSize(double size) { cornerSize_ = size; }
    [[nodiscard]] double CornerSize() const { return cornerSize_; }
    /// Rounds or cuts these corners as one step, in the size set before.
    bool CutCorners(const std::vector<int>& points, bool round);

    /// In the order in which the user picked it. A text is selected by its anchor point.
    [[nodiscard]] const sketch::SketchSelection& Selection() const { return selection_; }
    void ClearSelection();

    void FitAll();

    // --- Touch and pen input, in widget coordinates ---
    void Tap(const QPointF& at);
    void DoubleTap(const QPointF& at);
    /// Draws a shape from where the drag starts to where it ends, or moves a point.
    void DragStart(const QPointF& at);
    void DragMove(const QPointF& at);
    void DragEnd(const QPointF& at);
    /// Ends a drag without drawing, because a second finger started to move the view.
    void DragCancel(const QPointF& at);
    /// Draws the canvas at this size, without the widgets around it. The tablet shows it like this.
    void PaintCopy(QPainter& painter, const QSize& wanted);
    void PanBy(const QPointF& distance);
    void ZoomAt(const QPointF& at, double factor);
    /// How far from a point or curve a click still hits it, compared to a mouse.
    void SetReach(double factor) { reach_ = factor; }

    [[nodiscard]] QPointF ToScreen(const kernel::Vec2& at) const;
    [[nodiscard]] kernel::Vec2 ToSketch(const QPointF& at) const;

signals:
    void Changed();
    void ToolChanged();
    void Message(const QString& text);
    void DimensionActivated(int constraintId);
    /// The user clicked where a new text goes. `place` puts its anchor there, within an edit.
    void TextPlaced(const std::function<int()>& place);
    void TextActivated(int textId);
    void MenuRequested(const QPoint& globalPosition);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void Paint(QPainter& painter);
    /// Where a click lands: on a point, on a curve, or on neither.
    struct Snap {
        kernel::Vec2 at{};
        int point = 0;
        int curve = 0;
    };
    struct Label {
        int constraint = 0;
        QRectF box;
        QString text;
        bool isDimension = false;
    };

    [[nodiscard]] Snap SnapAt(const QPointF& screen) const;
    [[nodiscard]] int CurveAt(const QPointF& screen) const;
    /// The end of a line from the first click, straightened when it is nearly level or upright.
    [[nodiscard]] Snap Straightened(const Snap& end) const;
    [[nodiscard]] const document::SketchText* TextAt(const QPointF& screen) const;
    [[nodiscard]] QPainterPath PathOf(const document::SketchText& text) const;
    /// The point for a click, for use within an edit.
    int Place(const Snap& snap);
    /// Runs an edit that draws a whole shape. Ties the shape to the points and curves that were
    /// clicked, and makes construction lines of it if that is switched on.
    void DrawnShape(const std::function<sketch::EditError()>& draw);
    void Press(const QPointF& at);
    void Move(const QPointF& at, bool pressed);
    void Release(const QPointF& at);
    void Click(const QPointF& screen);
    void ClickSelect(const QPointF& screen);
    void SelectWithin(const QRectF& box);
    /// With `chain`, the next line starts where this one ends.
    void DrawnLine(const Snap& end, bool chain = true);
    void DrawnArc(const Snap& end);
    void DrawnRect(const Snap& end);
    void FinishSpline();
    void ProjectAt(const QPointF& screen);
    /// Shows why an edit failed, or updates the view after one that worked.
    bool Done(const sketch::EditError& error);
    void DropMissingSelection();

    [[nodiscard]] std::vector<Label> Labels() const;
    void DrawCurve(QPainter& painter, const kernel::ProfileCurve& curve) const;
    void DrawPreview(QPainter& painter) const;
    void DrawDimensionLines(QPainter& painter) const;

    sketch::SketchEditor editor_;
    std::vector<sketch::ProjectedEdge2D> model_;
    Tool tool_ = Tool::Select;
    bool construction_ = false;
    sketch::SketchSelection selection_;
    std::vector<Snap> clicks_; // Of the shape that is being drawn

    int sides_ = 6;
    double cornerSize_ = 2.0;
    double reach_ = 1.0;
    double scale_ = 4.0; // Pixels per millimetre
    kernel::Vec2 center_{};
    bool fitted_ = false; // Set by the first click or zoom. Until then, the view follows the window.
    QPointF cursor_;
    QPointF pressed_;
    std::optional<QPointF> panFrom_;
    std::optional<QPointF> boxFrom_;
    int draggedPoint_ = 0;
    bool dragging_ = false;
    bool drawingByDrag_ = false;
};

} // namespace spark3d::ui::desktop
