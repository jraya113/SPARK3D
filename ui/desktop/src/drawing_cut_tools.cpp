// Break Out, Slice and Crop, and the notes that measure a hole or a chamfer.

#include "drawing_canvas.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/feature_notes.hpp"

#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Anchor;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using drawing::ViewKind;
using kernel::Vec2;

namespace {

double Between(const Vec2& a, const Vec2& b) { return std::hypot(a.u - b.u, a.v - b.v); }

constexpr double kLeast = 1.0; // mm on the sheet. Two clicks closer together are one.

} // namespace

bool DrawingCanvas::CutsView(Tool tool) {
    return tool == Tool::BreakOut || tool == Tool::Slice || tool == Tool::Crop;
}

bool DrawingCanvas::MeasuresFeature(Tool tool) {
    return tool == Tool::HoleNote || tool == Tool::ChamferNote || tool == Tool::BendNote || tool == Tool::PunchNote;
}

QString DrawingCanvas::WhyNotCut(Tool tool, const View& view) const {
    if (view.kind == ViewKind::Detail) {
        return tr("A detail shows its own part already. Use the view that it was made from.");
    }
    if (view.kind == ViewKind::Draft) {
        return tr("A draft view shows no model. Use another view.");
    }
    if (tool == Tool::Crop) {
        return {};
    }
    if (!view.flat.empty()) {
        return tr("A flat pattern has no inside to show.");
    }
    if (tool == Tool::BreakOut && view.pictorial) {
        return tr("Use a straight view for this, not an isometric one.");
    }
    return {};
}

std::optional<drawing::Region> DrawingCanvas::CropTo(const View& view, const Vec2& at) const {
    if (clicks_.empty()) {
        return std::nullopt;
    }
    const Vec2 end = drawing::FromSheet(view, at);
    if (std::min(std::abs(end.u - clicks_[0].u), std::abs(end.v - clicks_[0].v)) * view.scale < 2.0 * kLeast) {
        return std::nullopt;
    }
    return drawing::Region{false, clicks_[0], end};
}

const View* DrawingCanvas::ViewNear(const Vec2& at) const {
    if (const View* view = ViewAt(at)) {
        return view;
    }
    const View* best = nullptr;
    double closest = 25.0; // mm. The line may start well outside the part.
    for (const auto& view : CurrentSheet().views) {
        if (view.id == toolView_) {
            continue;
        }
        const auto geometry = GeometryOf(view);
        const Vec2 low = drawing::ToSheet(view, geometry->low);
        const Vec2 high = drawing::ToSheet(view, geometry->high);
        const double distance = Between(at, {std::clamp(at.u, low.u, high.u), std::clamp(at.v, low.v, high.v)});
        if (distance < closest) {
            closest = distance;
            best = &view;
        }
    }
    return best;
}

void DrawingCanvas::ClickCut(const Vec2& at) {
    const View* view = ToolView();
    if (!view) {
        view = ViewAt(at);
        const QString why = view ? WhyNotCut(tool_, *view) : CurrentSheet().views.empty() ? tr("Add a base view first.") : tr("There is no view here.");
        if (!why.isEmpty()) {
            emit Message(why);
            return;
        }
        toolView_ = view->id;
        Prompt();
        Redraw();
        return;
    }
    switch (tool_) {
    case Tool::Crop: {
        if (clicks_.empty()) {
            clicks_.push_back(drawing::FromSheet(*view, at));
            break;
        }
        const auto region = CropTo(*view, at);
        if (!region) {
            emit Message(tr("The frame is too small."));
            return;
        }
        const int id = view->id;
        Edit(tr("Crop View"), [&](Drawing&, Sheet& sheet) { drawing::FindView(sheet, id)->crop = region; });
        SetTool(Tool::Select);
        SelectItem(id);
        return;
    }
    case Tool::BreakOut: {
        const Vec2 next = drawing::FromSheet(*view, at);
        const bool isAgain = !clicks_.empty() && Between(next, clicks_.back()) * view->scale < 0.3; // The second click of a double-click
        const bool closes = clicks_.size() > 2 && Between(next, clicks_.front()) * view->scale < Reach();
        if (isAgain || closes) {
            FinishTool();
            return;
        }
        clicks_.push_back(next);
        break;
    }
    case Tool::Slice: {
        const View* source = drawing::FindView(CurrentSheet(), sourceView_);
        if (!source) {
            source = ViewNear(at);
            if (!source || source->id == toolView_ || !drawing::HasSides(*source)) {
                emit Message(!source                        ? tr("There is no view here.")
                             : source->id == toolView_ ? tr("Draw the line in another view, one that sees the slice from its edge.")
                                                            : tr("Draw the line in a straight view of the whole part."));
                return;
            }
            sourceView_ = source->id;
            clicks_ = {SnapCut(*source, at)};
            break;
        }
        const drawing::Slice slice{source->id, clicks_[0], SnapCut(*source, at)};
        if (Between(slice.from, slice.to) * source->scale < kLeast) {
            return;
        }
        const int id = view->id;
        sourceView_ = 0;
        clicks_.clear();
        Edit(tr("Slice"), [&](Drawing&, Sheet& sheet) { drawing::FindView(sheet, id)->slices.push_back(slice); });
        Prompt(); // More lines may follow.
        if (const auto geometry = GeometryOf(*drawing::FindView(CurrentSheet(), id)); !geometry->error.empty()) {
            emit Message(QString::fromStdString(geometry->error));
        }
        return;
    }
    default:
        return;
    }
    Prompt();
    Redraw();
}

bool DrawingCanvas::FinishCut() {
    if (tool_ == Tool::Slice && toolView_ != 0 && clicks_.empty()) {
        SetTool(Tool::Select);
        return true;
    }
    if (tool_ != Tool::BreakOut || clicks_.size() < 3) {
        return false;
    }
    drawing::BreakOut breakOut;
    breakOut.outline = clicks_;
    if (!drawing::IsUsable(breakOut)) {
        breakOut.smooth = false; // Its corners may still do.
        if (!drawing::IsUsable(breakOut)) {
            emit Message(tr("The outline crosses itself. Press Esc to take points back."));
            return true;
        }
    }
    const int id = toolView_;
    SetTool(Tool::Select);
    SelectItem(id);
    emit BreakOutDrawn(id, breakOut);
    return true;
}

void DrawingCanvas::PaintCut(QPainter& painter, const QColor& color) const {
    const View* view = tool_ == Tool::Slice ? drawing::FindView(CurrentSheet(), sourceView_) : ToolView();
    if (!CutsView(tool_) || !view || clicks_.empty()) {
        return;
    }
    const auto shown = [&](const Vec2& at) { return ToScreen(drawing::ToSheet(*view, at)); };
    painter.setPen(QPen(color, 1.5, Qt::DashLine));
    if (tool_ == Tool::Crop) {
        painter.drawRect(QRectF(shown(clicks_[0]), ToScreen(cursor_)).normalized());
        return;
    }
    if (tool_ == Tool::Slice) {
        painter.drawLine(shown(clicks_[0]), shown(SnapCut(*view, cursor_)));
        return;
    }
    drawing::BreakOut breakOut;
    breakOut.outline = clicks_;
    const Vec2 next = drawing::FromSheet(*view, cursor_);
    const bool closes = clicks_.size() > 2 && Between(next, clicks_.front()) * view->scale < Reach();
    if (!closes && Between(next, clicks_.back()) > 0.0) {
        breakOut.outline.push_back(next);
    }
    QPolygonF outline;
    for (const auto& p : drawing::OutlineOf(breakOut)) {
        outline << shown(p);
    }
    painter.drawPolygon(outline);
    painter.setPen(QPen(color, closes ? 2.5 : 1.5));
    painter.drawRect(QRectF(shown(clicks_[0]) - QPointF(4, 4), QSizeF(8, 8))); // A click here closes it.
}

// --- Notes ---

std::optional<Anchor> DrawingCanvas::FeatureAt(const View& view, const Vec2& at) const {
    using Kind = drawing::SourceEdge::Kind;
    const auto geometry = GeometryOf(view);
    const Vec2 place = drawing::FromSheet(view, at);
    const drawing::SourceEdge* best = nullptr;
    double closest = Reach() / view.scale;
    const auto look = [&](const drawing::SourceEdge& edge) {
        const Anchor whole{edge.body, edge.edge, drawing::AnchorKind::Whole, {}};
        const bool fits = tool_ == Tool::ChamferNote ? edge.kind == Kind::Line
                          : tool_ == Tool::BendNote  ? drawing::BendNoteText(*geometry, whole, 1.0, info_.standard).has_value()
                          : tool_ == Tool::PunchNote ? drawing::PunchNoteText(*geometry, whole, 1.0, info_.standard).has_value()
                                                     : edge.kind == Kind::Circle || edge.kind == Kind::SideCircle;
        if (!fits || (!edge.visible && !(edge.hidden && view.hiddenLines)) || drawing::IsLeftOut(view, place)) {
            return;
        }
        if (const double distance = Between(place, drawing::NearestOn(edge, place)); distance < closest) {
            closest = distance;
            best = &edge;
        }
    };
    std::for_each(geometry->edges.begin(), geometry->edges.end(), look);
    if (tool_ == Tool::ChamferNote) { // On a turned part, the slanted line is the side of a cone.
        std::for_each(geometry->sides.begin(), geometry->sides.end(), look);
    }
    if (!best) {
        return std::nullopt;
    }
    Anchor out{best->body, best->edge, drawing::AnchorKind::Whole, best->middle};
    if (const auto found = drawing::Locate(*geometry, out)) {
        out.last = best->kind == Kind::Line ? best->middle : best->center;
    }
    return out;
}

std::optional<drawing::Note> DrawingCanvas::BuildFeatureNote(const Vec2& at) const {
    if (!MeasuresFeature(tool_) || picked_.size() != (tool_ == Tool::ChamferNote ? 2U : 1U)) {
        return std::nullopt;
    }
    drawing::Note note;
    note.view = toolView_;
    note.at = at;
    note.text = drawing::kMeasuredText;
    note.height = 0.0; // As its style says
    note.kind = tool_ == Tool::ChamferNote ? drawing::NoteKind::Chamfer
                : tool_ == Tool::BendNote  ? drawing::NoteKind::Bend
                : tool_ == Tool::PunchNote ? drawing::NoteKind::Punch
                                           : drawing::NoteKind::Hole;
    note.anchors = picked_;
    return note;
}

void DrawingCanvas::ClickFeature(const Vec2& at) {
    if (const auto note = BuildFeatureNote(at)) {
        const QString step = tool_ == Tool::ChamferNote ? tr("Chamfer Note")
                             : tool_ == Tool::BendNote  ? tr("Bend Note")
                             : tool_ == Tool::PunchNote ? tr("Punch Note")
                                                        : tr("Hole Note");
        Edit(step, [&](Drawing& drawing, Sheet& sheet) { drawing::AddNote(drawing, sheet, *note); });
        ResetTool(); // Usually more than one is wanted.
        Prompt();
        return;
    }
    const View* view = ToolView() ? ToolView() : ViewAt(at);
    if (view && view->pictorial) {
        emit Message(tr("Use a straight view for this, not an isometric one."));
        return;
    }
    const auto anchor = view ? FeatureAt(*view, at) : std::nullopt;
    if (!anchor) {
        emit Message(tool_ == Tool::ChamferNote ? tr("There is no straight edge here.")
                     : tool_ == Tool::BendNote  ? tr("There is no bend line here. Flat patterns have them.")
                     : tool_ == Tool::PunchNote ? tr("No punch made an edge here. Flat patterns show what was punched.")
                                                : tr("There is no circle here."));
        return;
    }
    const auto geometry = GeometryOf(*view);
    if (tool_ == Tool::HoleNote && !drawing::HoleNoteText(*geometry, *anchor, 1.0, info_.standard)) {
        emit Message(tr("This circle is no hole that is seen from the front, and has no thread."));
        return;
    }
    if (tool_ == Tool::ChamferNote && !picked_.empty() && !drawing::ChamferNoteText(*geometry, picked_[0], *anchor, 1.0, info_.standard)) {
        emit Message(tr("Click an edge that the slanted one makes an angle with."));
        return;
    }
    toolView_ = view->id;
    picked_.push_back(*anchor);
    Prompt();
    Redraw();
}

} // namespace spark3d::ui::desktop
