// What the running tool asks for in the status line.
#include "drawing_canvas.hpp"

namespace spark3d::ui::desktop {

using Tool = DrawingCanvas::Tool;

void DrawingCanvas::Prompt() {
    const auto started = clicks_.size();
    QString text;
    switch (tool_) {
    case Tool::Select:
        text = tr("Ready");
        break;
    case Tool::Projected:
        text = toolView_ == 0 ? tr("Click the view to project from.")
                              : tr("Move to a side for a straight view, or to a corner for an isometric one, and click.");
        break;
    case Tool::Auxiliary:
        text = started == 0 ? tr("Click a straight edge. The new view looks at it squarely.") : tr("Click where the view goes.");
        break;
    case Tool::Section:
        text = toolView_ == 0 ? tr("Click the view to cut.")
               : started == 0 ? tr("Click where the cutting line starts.")
               : started == 1 ? tr("Click where the cutting line ends or bends.")
               : isLineDone_  ? tr("Click where the section view goes.")
                              : tr("Click where the section view goes. Clicks on this view give the line more bends.");
        break;
    case Tool::Overlay:
        text = tr("Click the view that should show the parts in another position too.");
        break;
    case Tool::Detail:
        text = started == 0   ? (byTouch_ ? tr("Click the middle of what to enlarge.") : tr("Click the middle of what to enlarge. Right-click for a circle or a rectangle."))
               : started == 1 ? (rectangularDetails_ ? tr("Click a corner of the rectangle.") : tr("Click how large the circle is."))
                              : tr("Click where the detail view goes.");
        break;
    case Tool::Dimension:
        text = picked_.empty()       ? tr("Click an edge, a corner or a center.")
               : picked_.size() == 1 ? tr("Click a second edge or point, or click where the dimension goes.")
                                     : tr("Click where the dimension goes.");
        break;
    case Tool::Baseline:
    case Tool::Ordinate:
        text = picked_.empty()       ? tr("Click the edge or point to measure from.")
               : picked_.size() == 1 ? tr("Click the edges and points to measure to.")
                                     : tr("Click more edges and points, or click beside the part where the dimensions go.");
        break;
    case Tool::Chain:
        text = picked_.size() < 2 ? tr("Click the edges and points to measure between.")
                                  : tr("Click more edges and points, or click beside the part where the dimensions go.");
        break;
    case Tool::CenterMark:
        text = tr("Click a circle or an arc.");
        break;
    case Tool::CenterLine:
        text = picked_.empty() ? tr("Click the first of two lines, circles or points.") : tr("Click the second one.");
        break;
    case Tool::HoleCircle:
        text = picked_.size() < 3 ? tr("Click the holes that lie on a circle, at least three.") : tr("Click more holes, or click beside them to finish.");
        break;
    case Tool::SheetLine:
        text = started == 0 ? tr("Click where the line starts. It moves with a view when it starts there.")
               : started == 1 ? tr("Click the next point.")
                              : tr("Click the next point. Double-click or press Enter to finish.");
        break;
    case Tool::SheetRectangle:
        text = started == 0 ? tr("Click one corner.") : tr("Click the opposite corner.");
        break;
    case Tool::SheetCircle:
        text = started == 0 ? tr("Click the middle of the circle.") : tr("Click how large it is.");
        break;
    case Tool::SheetArc:
        text = started == 0 ? tr("Click where the arc starts.") : started == 1 ? tr("Click where it ends.") : tr("Click a point on the arc.");
        break;
    case Tool::Cloud:
        text = started == 0 ? tr("Click one corner of what has changed.") : tr("Click the opposite corner.");
        break;
    case Tool::RevisionTag:
        text = tr("Click where the revision mark goes.");
        break;
    case Tool::Text:
        text = tr("Click where the text goes.");
        break;
    case Tool::Leader:
        text = started == 0 ? tr("Click what the arrow points at.") : tr("Click where the text goes.");
        break;
    case Tool::Break:
        text = toolView_ == 0 ? tr("Click the view to shorten.")
               : started == 0 ? tr("Click where the part to leave out starts.")
                              : tr("Click where the part to leave out ends.");
        break;
    case Tool::Balloon:
        text = started == 0 ? tr("Click an edge of the part to number.") : tr("Click where the balloon goes.");
        break;
    case Tool::Datum:
    case Tool::SurfaceTexture:
    case Tool::GeometricTolerance:
    case Tool::Weld:
        text = started == 0 ? tr("Click the edge that the symbol belongs to.") : tr("Click where the symbol goes.");
        break;
    case Tool::OwnSymbol:
        text = started == 0 ? tr("Click where the symbol goes, or click an edge first for a symbol with an arrow.") : tr("Click where the symbol goes.");
        break;
    case Tool::Magnet:
        text = started == 0 ? tr("Click where the line starts. Notes, balloons and symbols close to it will stick to it.") : tr("Click where the line ends.");
        break;
    case Tool::SymbolFrame:
        text = started == 0 ? tr("Click one corner around the lines and texts that make the symbol.") : tr("Click the opposite corner.");
        break;
    case Tool::HoleTable:
        text = toolView_ == 0 ? tr("Click the view with the holes.")
               : started == 0 ? tr("Click the corner to measure the holes from.")
                              : tr("Click where the upper left corner of the table goes.");
        break;
    case Tool::BreakOut:
        text = toolView_ == 0 ? tr("Click the view to open.")
               : started < 3  ? tr("Click points around what should show its inside.")
                              : tr("Click more points. Click the first one again or press Enter to finish.");
        break;
    case Tool::Slice:
        text = toolView_ == 0 ? tr("Click the view that should show the slices.")
               : started == 0 ? tr("In another view, click where the slicing line starts. Press Enter when all lines are drawn.")
                              : tr("Click where the slicing line ends.");
        break;
    case Tool::Crop:
        text = toolView_ == 0 ? tr("Click the view to crop.") : started == 0 ? tr("Click one corner of what stays.") : tr("Click the opposite corner.");
        break;
    case Tool::HoleNote:
        text = picked_.empty() ? tr("Click the circle of a hole or a thread.") : tr("Click where the note goes.");
        break;
    case Tool::BendNote:
        text = picked_.empty() ? tr("Click a bend line of a flat pattern.") : tr("Click where the note goes.");
        break;
    case Tool::PunchNote:
        text = picked_.empty() ? tr("Click an edge that a punch made, in a flat pattern.") : tr("Click where the note goes.");
        break;
    case Tool::ChamferNote:
        text = picked_.empty()       ? tr("Click the slanted edge of the chamfer.")
               : picked_.size() == 1 ? tr("Click the edge to measure along.")
                                     : tr("Click where the note goes.");
        break;
    }
    if (tool_ != Tool::Select || !byTouch_) { // There a message covers part of the sheet.
        emit Message(text);
    }
}

} // namespace spark3d::ui::desktop
