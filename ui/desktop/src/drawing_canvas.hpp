#pragma once

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_editor.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QColor;
class QFrame;
class QLabel;
class QPainter;
class QPushButton;

namespace spark3d::ui::sheets {
struct SheetLook;
}

namespace spark3d::ui::desktop {

/// Shows one sheet of a drawing on the screen, in place of the 3D view. Clicks place views,
/// dimensions and notes, and move them. Every change is a step of the DrawingEditor.
class DrawingCanvas final : public QWidget {
    Q_OBJECT

public:
    enum class Tool {
        Select,
        Projected,
        Auxiliary,
        Section,
        Detail,
        Dimension,
        Text,
        Leader,
        Break,
        Balloon,
        Datum,
        SurfaceTexture,
        GeometricTolerance,
        Weld,
        HoleTable,
        Baseline,
        Chain,
        Ordinate,
        CenterMark,
        CenterLine,
        HoleCircle,
        SheetLine,
        SheetRectangle,
        SheetCircle,
        SheetArc,
        Cloud,
        RevisionTag,
        BreakOut,
        Slice,
        Crop,
        HoleNote,
        ChamferNote,
        BendNote,
        PunchNote,
        Overlay,
        OwnSymbol,
        Magnet,
        SymbolFrame // Around what becomes a symbol
    };

    explicit DrawingCanvas(drawing::DrawingEditor& editor, QWidget* parent = nullptr);
    ~DrawingCanvas() override;

    /// Call when the model or what the title block takes from the document has changed.
    void SetModel(std::shared_ptr<const drawing::Model> model, drawing::DocumentInfo info);
    [[nodiscard]] const drawing::Model& CurrentModel() const { return *model_; }
    [[nodiscard]] const drawing::DocumentInfo& Info() const { return info_; }

    void ShowSheet(int index);
    [[nodiscard]] int SheetIndex() const { return sheet_; }
    [[nodiscard]] const drawing::Sheet& CurrentSheet() const;
    /// What the sheet shows now, with a preview if there is one.
    [[nodiscard]] const drawing::SheetGraphics& Graphics() const { return graphics_; }

    /// Runs a change of the drawing as one step. `change` gets the sheet that is shown.
    void Edit(const QString& name, const std::function<void(drawing::Drawing&, drawing::Sheet&)>& change);
    /// Call after an undo or another change from outside.
    void AfterEdit();
    /// Shows another drawing until it is taken away again, for example while a panel is open.
    void SetPreview(std::optional<drawing::Drawing> preview);

    // --- Placing views, while the panel of a base view is open ---
    /// Where the base view and the views beside it go. The panel shows them with SetPreview, the
    /// base view first and the others last, in this order.
    struct Placing {
        struct Other {
            kernel::Vec2 at{}; // The middle, on the sheet
            drawing::Placement placement{};
        };
        int view = 0;                // ID of the base view
        kernel::Vec2 base{};         // The middle, on the sheet
        std::vector<Other> others{}; // Placed with a click
        std::optional<Other> next{}; // What a click at the mouse would add
    };
    /// Until StopPlacing, the base view can be dragged and turned, and clicks beside it add views.
    void StartPlacing(int view, const kernel::Vec2& center);
    void StopPlacing();
    [[nodiscard]] const std::optional<Placing>& CurrentPlacing() const { return placing_; }
    /// The parts of the small cube beside the base view, with their numbers, in widget coordinates.
    [[nodiscard]] std::vector<std::pair<int, QRectF>> CubeOfPlacing() const;

    void SetTool(Tool tool);
    [[nodiscard]] Tool CurrentTool() const { return tool_; }
    /// The cutting line of a section can have bends, so more clicks on the view add to it. After this the next
    /// click places the section, wherever it is. False when there is no line that could be finished.
    bool FinishCuttingLine();
    [[nodiscard]] bool CanFinishCuttingLine() const { return tool_ == Tool::Section && clicks_.size() > 1 && !isLineDone_; }
    /// New detail views show a rectangle instead of a circle.
    void SetRectangularDetails(bool on);
    [[nodiscard]] bool HasRectangularDetails() const { return rectangularDetails_; }
    /// Lets clicks place this symbol of the user's own.
    void PlaceOwnSymbol(int symbol);
    /// New balloons have this shape.
    void SetBalloonShape(drawing::BalloonShape shape) { balloonShape_ = shape; }
    [[nodiscard]] drawing::BalloonShape CurrentBalloonShape() const { return balloonShape_; }
    /// Lets a note or a symbol stick to the magnetic line close to it, or takes it off when there is none.
    void Stick(drawing::Sheet& sheet, int item) const;
    /// Goes one step back in the running tool, or ends it, or clears the selection.
    void Cancel();

    /// The ID of a view or another item, or 0.
    [[nodiscard]] int Selected() const { return selected_; }
    void SelectItem(int id);
    void DeleteSelected();

    void FitAll();
    /// How far the sheet is zoomed and where it lies.
    struct Look {
        double scale = 1.0;
        QPointF origin;
    };
    /// Empty while the whole sheet is shown.
    [[nodiscard]] std::optional<Look> CurrentLook() const { return fitted_ ? std::nullopt : std::optional(Look{scale_, origin_}); }
    void ShowLook(const std::optional<Look>& look);
    /// In widget coordinates, for a place on the sheet in mm.
    [[nodiscard]] QPointF ToScreen(const kernel::Vec2& at) const;
    [[nodiscard]] kernel::Vec2 FromScreen(const QPointF& at) const;

    // --- For the tablet, in widget coordinates ---
    /// Fingers hit things from further away, and the tablet's buttons lie over the edges.
    void SetByTouch(bool on);
    /// Times as far as with the mouse that a click may land beside something.
    void SetReach(double factor) { reach_ = factor; }
    void Tap(const QPointF& at);
    void DoubleTap(const QPointF& at);
    /// A drag moves the item under the finger, or else the sheet. With a tool it shows what a tap at
    /// that place would do, and does it at the end.
    void DragStart(const QPointF& at);
    void DragMove(const QPointF& at);
    void DragEnd(const QPointF& at);
    void DragCancel(const QPointF& at);
    /// Draws the canvas at this size, without the widgets around it. The tablet shows it like this.
    void PaintCopy(QPainter& painter, const QSize& wanted);
    void PanBy(const QPointF& distance);
    void ZoomAt(const QPointF& at, double factor);

signals:
    /// Another view of the model was worked out in the background.
    void ViewFinished();
    /// CurrentPlacing is different now. The preview has to follow.
    void PlacingChanged();
    /// The user turned the base view with the cube.
    void BaseTurned(const drawing::Frame& frame, bool pictorial);
    /// The user pressed Enter or the right button, or else Escape.
    void PlacingEnded(bool accepted);
    void Changed();
    /// It looks different now. The tablet shows a copy of it.
    void Redrawn();
    void ToolChanged();
    void Message(const QString& text);
    /// Double click on an item. 0 stands for the title block.
    void EditRequested(int id);
    /// The user clicked where a new note goes. Its text is still empty.
    void NotePlaced(const drawing::Note& note);
    /// The user clicked where a new sign goes. Its texts are still the usual ones.
    void SymbolPlaced(const drawing::Symbol& symbol);
    /// The user drew around what a view should show the inside of. How deep it goes is still open.
    void BreakOutDrawn(int view, const drawing::BreakOut& breakOut);
    /// The user clicked the view that should show another position of the parts.
    void OverlayWanted(int view);
    /// The user drew a frame around what should become a symbol.
    void SymbolFramed(const kernel::Vec2& corner, const kernel::Vec2& other);
    void MenuRequested(const QPoint& globalPosition);
    /// The same while a tool runs that has something to choose.
    void ToolMenuRequested(const QPoint& globalPosition);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    /// The chosen view and the one at the pointer
    void PaintSelection(QPainter& painter, const sheets::SheetLook& look, const QColor& chosen, const QColor& under, const QRectF& paper);
    /// What the running tool has so far
    void PaintTool(const drawing::View* view, QPainter& painter, const QColor& chosen, const QColor& under);
    /// Tools with clicks of their own; false for other tools
    bool ClickWithTool(const kernel::Vec2& at);
    /// Finds the view that a tool works on; true when the click is used up
    bool PickView(const drawing::View*& view, const kernel::Vec2& at);
    /// The edge that an auxiliary view looks at
    bool PickEdge(const drawing::View* view, const kernel::Vec2& at);
    /// One more corner of a cutting line
    bool AddCut(const kernel::Vec2& at, const drawing::View* view);
    /// The first places of details and leaders
    bool AddPlace(const drawing::View* view, const kernel::Vec2& at);
    void Paint(QPainter& painter);
    /// How far from something a click still hits it, in mm on the sheet.
    [[nodiscard]] double Reach() const;
    [[nodiscard]] const drawing::View* ViewAt(const kernel::Vec2& at) const;
    [[nodiscard]] int ItemAt(const kernel::Vec2& at) const;
    [[nodiscard]] std::shared_ptr<const drawing::ViewGeometry> GeometryOf(const drawing::View& view) const;
    [[nodiscard]] std::optional<drawing::Anchor> AnchorAt(const drawing::View& view, const kernel::Vec2& at) const;
    /// Whether the view draws a line here, also one that a dimension cannot use.
    [[nodiscard]] bool IsOnLine(const drawing::View& view, const drawing::Vec2& at) const;
    /// The view that the running tool works on, or null.
    [[nodiscard]] const drawing::View* ToolView() const;
    /// A place for the cutting line, in the coordinates of the view. It snaps to points of the
    /// model, to centers and to a level or upright line.
    [[nodiscard]] kernel::Vec2 SnapCut(const drawing::View& view, const kernel::Vec2& at) const;
    /// Whether a click here adds a bend to the cutting line, instead of placing the section.
    [[nodiscard]] bool GoesOnCutting(const kernel::Vec2& at) const;
    /// Why the tool cannot start in this view, or an empty text.
    [[nodiscard]] QString WhyNotFrom(const drawing::View& view) const;

    [[nodiscard]] const drawing::View* BaseOfPlacing() const;
    [[nodiscard]] QRectF FrameAround(const drawing::View& view) const;
    /// Around the base view and then the others, on the screen.
    [[nodiscard]] std::vector<QRectF> FramesOfPlacing() const;
    [[nodiscard]] std::optional<Placing::Other> NextOfPlacing(const QPointF& position) const;
    void TurnBase(int part);
    void PressPlacing(const QPointF& position);
    void MovePlacing(const QPointF& position);
    void ReleasePlacing();
    bool KeyWhilePlacing(int key);
    void PaintPlacing(QPainter& painter) const;

    void Redraw();
    void Press(const QPointF& position);
    void Move(const QPointF& position);
    void Release(const QPointF& position);
    /// Asks for the panel of what is there.
    void OpenAt(const QPointF& position);
    void ForgetHover();
    void Click(const kernel::Vec2& at);
    void ClickDimension(const kernel::Vec2& at);
    /// Adds what the running tool would make with a click at `at` to a drawing. False when it
    /// needs more clicks first.
    bool Build(drawing::Drawing& drawing, const kernel::Vec2& at) const;
    [[nodiscard]] kernel::Result<drawing::Dimension> BuildDimension(const kernel::Vec2& at) const;
    /// The sign that the running tool places with a click at `at`, or nothing.
    [[nodiscard]] std::optional<drawing::Symbol> BuildSymbol(const kernel::Vec2& at) const;
    void ClickSymbol(const kernel::Vec2& at);
    /// Tools that need two places on the sheet
    void ClickCorners(const kernel::Vec2& at);
    [[nodiscard]] drawing::Dimension InDefaultStyle(drawing::Dimension dimension) const;
    /// Tools that collect edges and points until a click beside them
    void ClickSet(const kernel::Vec2& at);
    void ClickCenter(const kernel::Vec2& at);
    void PlaceCenter();
    void ClickSketch(const kernel::Vec2& at);
    /// The sketch that the running tool makes with its clicks so far and `at`, or nothing.
    [[nodiscard]] std::optional<drawing::SheetSketch> BuildSketch(const kernel::Vec2& at) const;
    void PlaceSketch(drawing::SheetSketch sketch);
    /// In the coordinates of the tool's view, or on the sheet. It snaps to points of the model, to the first
    /// point and to level and upright lines.
    [[nodiscard]] kernel::Vec2 SnapSketch(const kernel::Vec2& at) const;
    // In drawing_cut_tools.cpp
    [[nodiscard]] static bool CutsView(Tool tool);
    [[nodiscard]] static bool MeasuresFeature(Tool tool);
    /// Why the tool cannot change this view, or an empty text.
    [[nodiscard]] QString WhyNotCut(Tool tool, const drawing::View& view) const;
    [[nodiscard]] std::optional<drawing::Region> CropTo(const drawing::View& view, const kernel::Vec2& at) const;
    /// The view here, or else one close by that is not the tool's.
    [[nodiscard]] const drawing::View* ViewNear(const kernel::Vec2& at) const;
    void ClickCut(const kernel::Vec2& at);
    bool FinishCut();
    void PaintCut(QPainter& painter, const QColor& color) const;
    /// The whole circle or straight edge that the note tool can measure here.
    [[nodiscard]] std::optional<drawing::Anchor> FeatureAt(const drawing::View& view, const kernel::Vec2& at) const;
    [[nodiscard]] std::optional<drawing::Note> BuildFeatureNote(const kernel::Vec2& at) const;
    void ClickFeature(const kernel::Vec2& at);
    /// Ends what a tool collects, as far as it is complete.
    bool FinishTool();
    /// Where the arrow of an item points, on the sheet.
    [[nodiscard]] std::optional<kernel::Vec2> TipOf(int id) const;
    void PlaceBuilt(const kernel::Vec2& at);
    void DragTo(drawing::Sheet& sheet, const kernel::Vec2& at) const;
    void Prompt();
    void ResetTool();
    void Compose();
    /// Shows how many views are still being worked out, with a button to stop that.
    void ShowProgress();
    void PlaceProgress();
    void UpdatePreview(const kernel::Vec2& at);

    drawing::DrawingEditor& editor_;
    std::shared_ptr<const drawing::Model> model_;
    drawing::DocumentInfo info_;
    int sheet_ = 0;
    drawing::SheetGraphics graphics_;
    std::optional<drawing::Drawing> preview_;

    std::optional<Placing> placing_;
    int held_ = -1;     // Of the views being placed, 0 for the base view
    int cubePart_ = -1; // Under the mouse

    Tool tool_ = Tool::Select;
    int toolView_ = 0;
    int sourceView_ = 0; // Where the line of a slice is drawn
    std::vector<kernel::Vec2> clicks_; // In the coordinates of the tool's view
    std::vector<drawing::Anchor> picked_;
    std::string pickedBody_; // For a balloon
    drawing::OwnSign ownSign_;
    drawing::BalloonShape balloonShape_ = drawing::BalloonShape::Circle;
    bool isLineDone_ = false; // Of a section
    bool rectangularDetails_ = false;
    int selected_ = 0;
    int hovered_ = 0;
    std::optional<drawing::Anchor> hoveredAnchor_;

    double scale_ = 2.0; // Pixels per millimetre
    QPointF origin_;     // Upper left corner of the paper
    bool fitted_ = true; // Until the user zooms, the sheet follows the size of the window.
    kernel::Vec2 cursor_{};
    std::optional<QPointF> panFrom_;
    std::optional<QPointF> pressed_;
    kernel::Vec2 dragFrom_{};
    bool dragTip_ = false; // Of an arrow, instead of its text or sign
    int dragPoint_ = -1;   // Of a sketch, instead of all of it
    bool dragging_ = false;
    bool byTouch_ = false;
    double reach_ = 1.0;

    QFrame* progress_ = nullptr;
    QLabel* progressText_ = nullptr;
    QPushButton* progressButton_ = nullptr;
};

} // namespace spark3d::ui::desktop
