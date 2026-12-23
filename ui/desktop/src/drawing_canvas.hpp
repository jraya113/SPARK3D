#pragma once

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_editor.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include <QPointF>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QFrame;
class QLabel;
class QPushButton;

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
        RevisionTag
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

    void SetTool(Tool tool);
    [[nodiscard]] Tool CurrentTool() const { return tool_; }
    /// Goes one step back in the running tool, or ends it, or clears the selection.
    void Cancel();

    /// The ID of a view or another item, or 0.
    [[nodiscard]] int Selected() const { return selected_; }
    void SelectItem(int id);
    void DeleteSelected();

    void FitAll();
    /// In widget coordinates, for a place on the sheet in mm.
    [[nodiscard]] QPointF ToScreen(const kernel::Vec2& at) const;
    [[nodiscard]] kernel::Vec2 FromScreen(const QPointF& at) const;

    // --- For the tablet, in widget coordinates ---
    /// Fingers hit things from further away, and the tablet's buttons lie over the edges.
    void SetByTouch(bool on);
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
    void MenuRequested(const QPoint& globalPosition);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void Paint(QPainter& painter);
    /// How far from something a click still hits it, in mm on the sheet.
    [[nodiscard]] double Reach() const;
    [[nodiscard]] const drawing::View* ViewAt(const kernel::Vec2& at) const;
    [[nodiscard]] int ItemAt(const kernel::Vec2& at) const;
    [[nodiscard]] std::shared_ptr<const drawing::ViewGeometry> GeometryOf(const drawing::View& view) const;
    [[nodiscard]] std::optional<drawing::Anchor> AnchorAt(const drawing::View& view, const kernel::Vec2& at) const;
    /// The view that the running tool works on, or null.
    [[nodiscard]] const drawing::View* ToolView() const;
    /// A place for the cutting line, in the coordinates of the view. It snaps to points of the
    /// model, to centers and to a level or upright line.
    [[nodiscard]] kernel::Vec2 SnapCut(const drawing::View& view, const kernel::Vec2& at) const;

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

    Tool tool_ = Tool::Select;
    int toolView_ = 0;
    std::vector<kernel::Vec2> clicks_; // In the coordinates of the tool's view
    std::vector<drawing::Anchor> picked_;
    std::string pickedBody_; // For a balloon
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

    QFrame* progress_ = nullptr;
    QLabel* progressText_ = nullptr;
    QPushButton* progressButton_ = nullptr;
};

} // namespace spark3d::ui::desktop
