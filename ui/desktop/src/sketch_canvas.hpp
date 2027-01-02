#pragma once

#include "formula_reader.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/sketch_sizes.hpp"
#include "spark3d/sketch/datum_projection.hpp"
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/sketch_shapes.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QTransform>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QLineEdit;
class QPainter;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// The places that a click snaps to while drawing. Selecting always takes what is under the pointer.
struct SketchSnaps {
    bool on = true;
    bool ends = true;      // Ends of lines and arcs, corners, points and the origin
    bool middles = true;   // Of lines
    bool centers = true;   // Of circles and arcs
    bool quadrants = true; // Of circles and arcs: right, top, left and bottom
    bool crossings = true; // Where two curves cross
    bool curves = true;    // Anywhere on a curve
    bool model = true;     // Also corners, middles and centers of the edges of the model
};

/// Draws the open sketch over the 3D view, where it lies in the model. The view can be turned while
/// the sketch is open. The canvas turns clicks into edits of a SketchEditor, which keeps the
/// geometry in line with its constraints.
/// What a check points out in the sketch, by ID or by place
struct SketchMarks {
    std::vector<int> constraints;
    std::vector<int> curves;
    std::vector<int> points;
    std::vector<kernel::Vec2> rings;
    std::optional<kernel::Vec2> chosen; // With a larger ring
};

class SketchCanvas final : public QWidget {
    Q_OBJECT

public:
    enum class Tool {
        Select,
        Line,
        Circle,
        CircleTwoPoint,
        CircleThreePoint,
        CircleTangent,
        Ellipse,
        Arc,
        ArcThrough,
        ArcTangent,
        Rect,
        RectThreePoint,
        RectCenter,
        RectThreePointCenter,
        Slot,
        SlotOverall,
        SlotCenterPoint,
        SlotThreePointArc,
        SlotCenterArc,
        Polygon,
        Spline,
        ControlSpline,
        Point,
        Text,
        Project,
        Trim,
        Extend,
        Split,
        Fillet,
        Chamfer,
        Dimension, // Collects what to measure
        Constrain  // Collects what to put a constraint on
    };

    explicit SketchCanvas(QWidget* parent = nullptr);

    /// The 3D view below the canvas, of the same size, whose camera the sketch follows. Without one,
    /// the canvas has a camera of its own and shows the edges of the model instead.
    void SetView(viewport::ViewportWidget* view);
    /// How the dimensions are shown. The sketch itself is always in millimeters.
    void SetUnit(document::LengthUnit unit) {
        unit_ = unit;
        update();
    }
    [[nodiscard]] document::LengthUnit ShownUnit() const { return unit_; }
    /// Gives a camera the projection that the user chose, with or without perspective.
    using Projector = std::function<viewport::CameraState(const viewport::CameraState&)>;
    void SetProjector(Projector projector) { projector_ = std::move(projector); }

    /// Opens a sketch on `plane`. `model` holds the edges of the bodies to project from, and
    /// `around` the points of the model that should be in view. `fromBehind` shows the sketch from the
    /// side that the plane faces away from, with its first axis running left.
    void Open(document::SketchData sketch, const kernel::Plane3& plane, std::vector<sketch::ProjectedEdge2D> model,
              std::vector<kernel::Vec3> around, bool fromBehind = false);

    /// The planes, axes and points of the model that the Project tool takes. Call after Open.
    void SetDatums(std::vector<sketch::ProjectedDatum> datums);
    /// Projects one that was clicked outside the canvas. False when the Project tool is not on.
    bool TakeDatum(const std::string& id);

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

    /// New lines become centerlines while this is on.
    void SetCenterlineMode(bool on) { options_.centerline = on; }
    [[nodiscard]] bool CenterlineMode() const { return options_.centerline; }
    /// New dimensions only show a size while this is on.
    void SetDrivenMode(bool on) { drivenMode_ = on; }
    [[nodiscard]] bool DrivenMode() const { return drivenMode_; }
    /// Whether the signs of constraints show. Dimensions always do.
    void SetConstraintsShown(bool on);
    [[nodiscard]] bool ConstraintsShown() const { return constraintsShown_; }
    /// Marks the places where the profile is open.
    void SetOpenEndsShown(bool on);
    [[nodiscard]] bool OpenEndsShown() const { return openEndsShown_; }
    /// Whether a drag keeps tangent, parallel and equal curves so, also without constraints.
    void SetRelationsKept(bool on) { editor_.SetKeepRelations(on); }
    [[nodiscard]] bool RelationsKept() const { return editor_.KeepsRelations(); }
    /// Opens a box at a dimension to type its size into.
    void EditSize(int constraint);
    /// Whether the first dimension of a sketch without a model around it makes the whole sketch that large.
    void SetFirstSizeScales(bool on) { firstSizeScales_ = on; }
    /// Gives a dimension its size. Call AfterEdit then, as after other edits from outside.
    sketch::EditError SetSize(int constraint, double value, const std::string& formula);
    /// Adds a dimension with a size that the user has typed.
    sketch::EditError AddSize(const document::SketchConstraint& dimension);
    /// Draws these in red until the next call.
    void SetMarks(SketchMarks marks);
    [[nodiscard]] const SketchMarks& Marks() const { return marks_; }

    void SetSnaps(const SketchSnaps& snaps);
    [[nodiscard]] const SketchSnaps& Snaps() const { return snaps_; }
    /// Gives the edges of the face that shows at a place of the canvas, as IDs of its body and the edge.
    using FaceFinder = std::function<std::vector<std::pair<std::string, std::string>>(const QPointF&)>;
    void SetFaceFinder(FaceFinder finder) { faceFinder_ = std::move(finder); }

    /// What the polygon tool draws.
    void SetPolygon(int sides, bool circumscribed) {
        options_.sides = sides;
        options_.circumscribed = circumscribed;
    }
    [[nodiscard]] const sketch::ShapeOptions& Polygon() const { return options_; }
    /// Works out what is typed while drawing, when it is not a plain number.
    using Evaluator = FormulaReader;
    void SetEvaluator(Evaluator evaluator) { evaluator_ = std::move(evaluator); }
    /// While `taker` is set, a panel asks for a size: every dimension shows its name, and a click on one gives the
    /// name to `taker`. `size` is the dimension that the panel changes, or 0 for a new one.
    void OfferNames(std::function<void(const QString&)> taker, int size = 0);
    /// The sizes that show at the pointer, as they read now.
    [[nodiscard]] QStringList ShownSizes() const;
    /// The radius of the fillet tool, or the distance of the chamfer tool.
    void SetCornerSize(double size) { cornerSize_ = size; }
    [[nodiscard]] double CornerSize() const { return cornerSize_; }
    /// Rounds or cuts these corners as one step, in the size set before.
    bool CutCorners(const std::vector<int>& points, bool round);

    /// In the order in which the user picked it. A text is selected by its anchor point.
    [[nodiscard]] const sketch::SketchSelection& Selection() const { return selection_; }
    void ClearSelection();

    /// Shows the sketch and the model as large as they fit, from the same side as now.
    void FitAll();
    /// Turns the view so that the sketch is seen head-on, and shows all of it.
    void FaceSketch(bool animate);
    [[nodiscard]] bool FacesSketch() const { return FacesSketch(camera_); }
    [[nodiscard]] bool FacesSketch(const viewport::CameraState& camera) const;
    /// The view from before the sketch. It is made wider when what was drawn would run out of it.
    [[nodiscard]] viewport::CameraState BackTo(const viewport::CameraState& before) const;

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
    /// The place of the sketch that shows at a point. Empty when the sketch is seen too much from
    /// the side to tell.
    [[nodiscard]] std::optional<kernel::Vec2> ToSketch(const QPointF& at) const;

signals:
    void Changed();
    /// A line, circle, rectangle or another shape was drawn, and is in the sketch now.
    void ShapePlaced();
    void ToolChanged();
    /// The Constrain tool has added to the selection.
    void Picked();
    void Message(const QString& text);
    /// A dimension was double-clicked on a canvas that shows somewhere else, where no box can open.
    void DimensionActivated(int constraintId);
    /// The user clicked where a new text goes. `place` puts its anchor there, within an edit.
    void TextPlaced(const std::function<int()>& place);
    void TextActivated(int textId);
    void EquationActivated(int curveId);
    void ImageActivated(int imageId);
    void MenuRequested(const QPoint& globalPosition);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    friend class SnapSearch; // Finds the place that the cursor snaps to

    void Paint(QPainter& painter);
    using Snap = sketch::SketchClick;
    struct Label {
        int constraint = 0;
        QRectF box;
        QString text;
        bool isDimension = false;
        QString icon{}; // Of a constraint, the same as in the ribbon
    };
    enum class Axis { None, First, Second, Origin };
    /// What a click would take now.
    struct Hover {
        int point = 0;
        int curve = 0;
        int constraint = 0;
        Axis axis = Axis::None;
        std::vector<std::size_t> edges{}; // Of the model, for the Project tool
        std::optional<std::size_t> datum{};

        bool operator==(const Hover&) const = default;
    };

    void SetCamera(const viewport::CameraState& camera);
    void MoveCamera(const viewport::CameraState& camera, bool animate);
    /// Comes closer after the first closed shape of a new part, when that is tiny on the screen.
    void EnlargeSmallShape();
    [[nodiscard]] viewport::CameraState Fitted(const viewport::CameraState& camera) const;
    [[nodiscard]] kernel::Vec3 InModel(const kernel::Vec2& at) const;
    /// The direction from the sketch to where it is seen from
    [[nodiscard]] kernel::Vec3 Front() const;
    /// Seen from behind, the first axis of the sketch and the direction of a line are mirrored, but
    /// people type sizes as they see them.
    [[nodiscard]] bool IsMirrored(std::size_t size, bool isAngle) const;
    /// From the sketch to the screen. The third coordinate is the depth, 1 without perspective.
    [[nodiscard]] const QTransform& Lens() const;
    /// The distance on the screen.
    [[nodiscard]] double Pixels(const kernel::Vec2& a, const kernel::Vec2& b) const;
    [[nodiscard]] double PixelsTo(const std::vector<kernel::Vec2>& samples, const QPointF& at) const;
    [[nodiscard]] QPainterPath PathThrough(const std::vector<kernel::Vec2>& points) const;
    /// Hands mouse input that moves the view to the 3D view.
    void PassToView(QEvent* event);

    /// What is under the pointer, for selecting it.
    [[nodiscard]] Snap PickAt(const QPointF& screen) const;

    // --- Snaps and highlights, in sketch_canvas_snaps.cpp ---
    /// Where a click goes while drawing.
    [[nodiscard]] Snap SnapAt(const QPointF& screen) const;
    /// Whether the point is the center of a curve and nothing else.
    [[nodiscard]] bool IsCenter(int point) const;
    [[nodiscard]] QString NameOf(const Snap& snap) const;
    void DrawSnap(QPainter& painter, const Snap& snap, bool named) const;
    /// Writes a name to the upper left of a place on the screen.
    void DrawName(QPainter& painter, const QPointF& at, const QString& name) const;
    /// What the Project tool takes at a place: an edge, an axis of the sketch, a plane, axis or point of the
    /// model, or all edges of a face.
    [[nodiscard]] Hover ProjectableAt(const QPointF& screen) const;
    [[nodiscard]] std::optional<std::size_t> EdgeAt(const QPointF& screen) const;
    [[nodiscard]] Axis AxisAt(const QPointF& screen) const;
    void HoverOver(const QPointF& screen);
    void DrawHover(QPainter& painter) const;

    // --- Planes, axes and points of the model, in sketch_canvas_datums.cpp ---
    [[nodiscard]] static bool IsOffered(const sketch::ProjectedDatum& datum);
    [[nodiscard]] std::vector<kernel::Vec2> TraceOf(const sketch::ProjectedDatum& datum) const;
    [[nodiscard]] std::optional<std::size_t> DatumAt(const QPointF& screen) const;
    void ProjectDatum(const sketch::ProjectedDatum& datum);
    void DrawDatums(QPainter& painter) const;
    void DrawDatumHover(QPainter& painter, std::size_t index) const;

    [[nodiscard]] std::vector<kernel::Vec2> SamplesOf(const sketch::ProjectedEdge2D& edge) const;
    void DrawEdge(QPainter& painter, const sketch::ProjectedEdge2D& edge) const;
    [[nodiscard]] int CurveAt(const QPointF& screen) const;
    /// Whether a curve runs through the whole view: an axis of the sketch, or a plane or axis of the model.
    [[nodiscard]] static bool IsEndless(const document::SketchCurve& curve) {
        return sketch::SketchEditor::IsAxisLine(curve) || sketch::SketchEditor::IsDatumLine(curve);
    }
    /// Such a curve as far as it is drawn. What the sketch keeps is only a short piece of it.
    [[nodiscard]] std::vector<kernel::Vec2> WholeAxis(const document::SketchCurve& axis) const;
    [[nodiscard]] bool IsAxisEnd(int point) const;
    [[nodiscard]] static std::optional<sketch::Shape> ShapeOf(Tool tool);
    [[nodiscard]] bool IsSplineTool() const { return tool_ == Tool::Spline || tool_ == Tool::ControlSpline; }
    /// The end of a line from the first click, straightened when it is nearly level or upright.
    [[nodiscard]] Snap Straightened(const Snap& end) const;
    [[nodiscard]] const document::SketchText* TextAt(const QPointF& screen) const;
    [[nodiscard]] QPainterPath PathOf(const document::SketchText& text) const;
    /// Places a point of its own, also on the origin, where holes can go.
    int PlacePoint(const Snap& snap);

    // --- Shapes that a few clicks draw, in sketch_canvas_shapes.cpp ---
    /// Where the next click of the shape goes, with the sizes that are typed.
    [[nodiscard]] Snap Aim(const QPointF& screen) const;
    void TakeClick(const QPointF& screen);
    /// The shape of the tool, or the arc that is dragged out of the end of a line.
    [[nodiscard]] std::optional<sketch::Shape> CurrentShape() const;
    /// Starts an arc when the Line tool is dragged away from the end of a line or an arc.
    void TryArcDrag();
    void EndShape();
    [[nodiscard]] QString Prompt() const;
    [[nodiscard]] std::vector<sketch::ShapeSize> NextSizes(const kernel::Vec2& at) const;
    /// What is typed for each size. Nothing for one that is not typed or makes no sense yet.
    /// A size in millimeters or degrees.
    struct TypedSize {
        double value = 0.0;
        std::string formula; // Empty for a plain number
    };
    [[nodiscard]] std::optional<TypedSize> ReadSize(QString text, bool isAngle) const;
    [[nodiscard]] std::vector<std::optional<TypedSize>> ReadSizes() const;
    [[nodiscard]] std::vector<std::optional<double>> TypedValues() const;
    /// Reads a plain number, also with a decimal comma or a unit behind it.
    [[nodiscard]] static std::optional<double> PlainNumber(QString text);
    [[nodiscard]] bool HasTyped() const;
    [[nodiscard]] bool TakesKey(const QKeyEvent& event) const;
    void TypeKey(const QKeyEvent& event);
    void DrawShapePreview(QPainter& painter, const Snap& end) const;
    void DrawSizes(QPainter& painter, const kernel::Vec2& at) const;
    [[nodiscard]] QFont SizeFont() const;
    [[nodiscard]] QSizeF RoomOfSize() const; // For one of the boxes with the sizes
    [[nodiscard]] QPointF CornerOfSizes(const kernel::Vec2& at) const;
    /// What is typed next goes into the size at this place. False when there is none.
    bool ChooseSize(const QPointF& screen);

    // --- Dimensions, in sketch_canvas_dimensions.cpp ---
    /// Where a dimension shows, on the screen.
    struct SizeDrawing {
        QPointF label;
        QPainterPath lines;
    };
    /// The arc of an angle
    void LayOutAngle(const document::SketchConstraint& dimension, kernel::Vec2& label, const kernel::Vec2& middle, SizeDrawing& out,
                     const document::SketchData& drawn) const;
    [[nodiscard]] SizeDrawing LayOut(const document::SketchConstraint& dimension) const;
    /// The middle of what a dimension measures. Its place is counted from here.
    [[nodiscard]] kernel::Vec2 MiddleOf(const document::SketchConstraint& dimension) const;
    [[nodiscard]] QString SizeText(const document::SketchConstraint& dimension) const;
    /// The dimension of the selection when its text goes to `at`. Between two points that are not
    /// level, the side decides what it measures: across, upwards or straight.
    [[nodiscard]] std::optional<document::SketchConstraint> DimensionAt(const kernel::Vec2& at) const;
    void ClickDimension(const Snap& snap);
    /// Scales the sketch to its first dimension, which `wanted` holds. False when that does not apply.
    bool ScaleToFirstSize(const document::SketchData& wanted, int constraint);
    void DrawDimensions(QPainter& painter) const;
    void DrawCurves(QPainter& painter) const;
    void DrawPoints(QPainter& painter) const; // And texts
    void DrawLabels(QPainter& painter);
    void PlaceSizeBox();
    void CloseSizeBox();
    /// While a size is typed, a click on another dimension puts its name into the formula.
    /// So does a tap up to `reach` pixels beside it.
    bool TakeSizeName(const QPointF& screen, double reach = 0.0);
    /// Whether a size is typed that can use the names of the others.
    [[nodiscard]] bool WantsName() const { return sizeBoxFor_ != 0 || nameTaker_; }
    /// Takes over what is typed in the box, and closes it.
    void TakeSizeBox();

    void Press(const QPointF& at);
    void Move(const QPointF& at, bool pressed);
    void Release(const QPointF& at);
    void Click(const QPointF& screen);
    void ClickSelect(const QPointF& screen);
    void SelectWithin(const QRectF& box);
    void FinishSpline();
    void ProjectAt(const QPointF& screen);
    /// Shows why an edit failed, or updates the view after one that worked.
    bool Done(const sketch::EditError& error);
    void DropMissingSelection();

    /// How far to draw the axes, so that they leave the view.
    [[nodiscard]] double AxisReach() const;
    [[nodiscard]] std::vector<Label> Labels() const;
    void DrawCurve(QPainter& painter, const kernel::ProfileCurve& curve) const;
    void DrawPreview(QPainter& painter) const;
    void DrawMarks(QPainter& painter) const;

    sketch::SketchEditor editor_;
    document::LengthUnit unit_ = document::LengthUnit::Millimeter;
    std::vector<sketch::ProjectedEdge2D> model_;
    std::vector<sketch::ProjectedDatum> datums_;
    Tool tool_ = Tool::Select;
    bool construction_ = false;
    sketch::SketchSelection selection_;
    std::vector<Snap> clicks_; // Of the shape that is being drawn
    std::vector<sketch::TypedSize> sizes_; // Typed for the clicks before the next one
    std::vector<QString> typed_; // For the next click
    std::size_t field_ = 0; // The size that takes what is typed
    std::optional<QPointF> sizesAt_; // While something is typed, the sizes stay here, so that a click reaches them.
    Evaluator evaluator_;

    QLineEdit* sizeBox_ = nullptr; // Open while a dimension is typed
    int sizeBoxFor_ = 0;
    std::function<void(const QString&)> nameTaker_; // Of a panel that asks for a size
    int nameTakerFor_ = 0;
    bool drivenMode_ = false;
    bool constraintsShown_ = true;
    bool openEndsShown_ = false;
    bool firstSizeScales_ = true;
    int freshSize_ = 0; // A dimension that was placed and has no size from the user yet
    SketchMarks marks_;
    int draggedSize_ = 0; // The dimension whose text is dragged

    sketch::ShapeOptions options_;
    double cornerSize_ = 2.0;
    double reach_ = 1.0;
    QPointer<viewport::ViewportWidget> view_;
    Projector projector_;
    kernel::Plane3 plane_{};
    bool fromBehind_ = false;
    std::vector<kernel::Vec3> around_;
    viewport::CameraState camera_{};
    void DrawImages(QPainter& painter);
    std::map<int, std::pair<std::shared_ptr<const std::string>, QImage>> images_; // By ID, unpacked
    mutable QTransform lens_;
    mutable QSize lensSize_; // Of the widget when lens_ was computed. Empty when it is out of date.
    /// Set by the first click or zoom. Until then, a canvas without a 3D view follows the window.
    bool fitted_ = false;
    QPointF cursor_;
    QPointF pressed_;
    std::optional<QPointF> panFrom_;
    bool viewDrag_ = false; // The 3D view takes this drag.
    std::optional<QPointF> boxFrom_;
    int draggedPoint_ = 0;
    bool dragging_ = false;
    bool drawingByDrag_ = false;
    bool arcDrag_ = false;
    SketchSnaps snaps_;
    bool snapsPaused_ = false; // While Ctrl is held
    FaceFinder faceFinder_;
    Hover hover_;
    std::map<QString, QImage> signs_; // Pictures of constraints, by name, theme and size
    [[nodiscard]] const QImage& SignOf(const QString& icon, double ratio);
};

} // namespace spark3d::ui::desktop
