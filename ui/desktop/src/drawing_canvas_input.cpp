// Mouse, fingers and keys, and dragging items.
#include "drawing_canvas.hpp"

#include "drawing_canvas_parts.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using kernel::Vec2;

void DrawingCanvas::DragTo(Sheet& sheet, const Vec2& at) const {
    const Vec2 by = Minus(at, dragFrom_);
    if (drawing::FindView(sheet, selected_)) {
        drawing::MoveView(sheet, selected_, by);
    } else if (auto* dimension = drawing::FindDimension(sheet, selected_)) {
        const View& view = *drawing::FindView(sheet, dimension->view);
        const Vec2 text = drawing::ToSheet(view, dimension->textAt);
        dimension->textAt = drawing::FromSheet(view, {text.u + by.u, text.v + by.v});
    } else if (auto* note = drawing::FindNote(sheet, selected_)) {
        if (dragTip_) {
            note->tip = drawing::FromSheet(*drawing::FindView(sheet, note->view), at);
        } else {
            note->at = {note->at.u + by.u, note->at.v + by.v};
            Stick(sheet, note->id);
        }
    } else if (auto* symbol = drawing::FindSymbol(sheet, selected_)) {
        if (dragTip_) {
            symbol->tip = drawing::FromSheet(*drawing::FindView(sheet, symbol->view), at);
        } else {
            symbol->at = {symbol->at.u + by.u, symbol->at.v + by.v};
            Stick(sheet, symbol->id);
        }
    } else if (auto* table = drawing::FindTable(sheet, selected_)) {
        table->at = {table->at.u + by.u, table->at.v + by.v};
    } else if (auto* line = drawing::FindMagnet(sheet, selected_)) {
        if (dragPoint_ != 1) {
            line->from = {line->from.u + by.u, line->from.v + by.v};
        }
        if (dragPoint_ != 0) {
            line->to = {line->to.u + by.u, line->to.v + by.v};
        }
        for (const int id : dragPoint_ < 0 ? line->items : std::vector<int>{}) { // They go along with the whole line.
            auto* text = drawing::FindNote(sheet, id);
            auto* sign = drawing::FindSymbol(sheet, id);
            if (Vec2* place = text ? &text->at : sign ? &sign->at : nullptr) {
                *place = {place->u + by.u, place->v + by.v};
            }
        }
        drawing::PutOnMagnets(sheet);
    } else if (auto* picture = drawing::FindPicture(sheet, selected_)) {
        picture->at = {picture->at.u + by.u, picture->at.v + by.v};
    } else if (auto* sketch = drawing::FindSketch(sheet, selected_)) {
        const View* view = drawing::FindView(std::as_const(sheet), sketch->view);
        for (std::size_t i = 0; i < sketch->points.size(); ++i) {
            if (dragPoint_ >= 0 && static_cast<int>(i) != dragPoint_) {
                continue;
            }
            auto& p = sketch->points[i];
            const Vec2 place = view ? drawing::ToSheet(*view, p) : p;
            const Vec2 moved{place.u + by.u, place.v + by.v};
            p = view ? drawing::FromSheet(*view, moved) : moved;
        }
    }
}

void DrawingCanvas::Stick(Sheet& sheet, int item) const {
    const auto* note = drawing::FindNote(std::as_const(sheet), item);
    const auto* symbol = drawing::FindSymbol(std::as_const(sheet), item);
    if (note || symbol) {
        constexpr double kPull = 4.0; // mm
        drawing::StickTo(sheet, item, drawing::MagnetAt(sheet, note ? note->at : symbol->at, std::max(kPull, Reach())));
    }
}

void DrawingCanvas::mousePressEvent(QMouseEvent* event) {
    setFocus();
    const Vec2 at = FromScreen(event->position());
    if (event->button() == Qt::MiddleButton) {
        panFrom_ = event->position();
        return;
    }
    if (placing_) {
        if (event->button() == Qt::LeftButton) {
            PressPlacing(event->position());
        } else if (event->button() == Qt::RightButton) {
            emit PlacingEnded(true);
        }
        return;
    }
    if (event->button() == Qt::RightButton) {
        if (CanFinishCuttingLine() || tool_ == Tool::Detail) {
            emit ToolMenuRequested(event->globalPosition().toPoint());
            return;
        }
        if (tool_ != Tool::Select) {
            SetTool(Tool::Select);
            return;
        }
        SelectItem(ItemAt(at));
        emit MenuRequested(event->globalPosition().toPoint());
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    if (tool_ != Tool::Select) {
        Click(at);
        return;
    }
    if (preview_) {
        return; // A panel shows what it would do. It has to be closed first.
    }
    Press(event->position());
}

void DrawingCanvas::Press(const QPointF& position) {
    const Vec2 at = FromScreen(position);
    SelectItem(ItemAt(at));
    pressed_ = position;
    dragFrom_ = at;
    const auto tip = TipOf(selected_);
    dragTip_ = tip && Length(Minus(at, *tip)) < 1.5 * Reach();
    dragPoint_ = -1;
    if (const auto* line = drawing::FindMagnet(CurrentSheet(), selected_)) {
        const double first = Length(Minus(at, line->from));
        const double second = Length(Minus(at, line->to));
        dragPoint_ = std::min(first, second) > 1.2 * Reach() ? -1 : first < second ? 0 : 1;
    }
    if (const auto* sketch = drawing::FindSketch(CurrentSheet(), selected_); sketch && sketch->points.size() > 1) {
        const View* view = drawing::FindView(CurrentSheet(), sketch->view);
        double closest = 1.2 * Reach();
        for (std::size_t i = 0; i < sketch->points.size(); ++i) {
            const Vec2 place = view ? drawing::ToSheet(*view, sketch->points[i]) : sketch->points[i];
            if (const double distance = Length(Minus(at, place)); distance < closest) {
                closest = distance;
                dragPoint_ = static_cast<int>(i);
            }
        }
    }
}

void DrawingCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (panFrom_) {
        PanBy(event->position() - *panFrom_);
        panFrom_ = event->position();
        return;
    }
    Move(event->position());
}

void DrawingCanvas::PanBy(const QPointF& distance) {
    origin_ += distance;
    fitted_ = false;
    Redraw();
}

void DrawingCanvas::Move(const QPointF& position) {
    if (placing_) {
        MovePlacing(position);
        return;
    }
    cursor_ = FromScreen(position);
    if (pressed_ && selected_ != 0) {
        if (!dragging_ && (position - *pressed_).manhattanLength() < QApplication::startDragDistance()) {
            return;
        }
        dragging_ = true;
        Drawing moved = editor_.Get();
        DragTo(moved.sheets[static_cast<std::size_t>(sheet_)], cursor_);
        SetPreview(std::move(moved));
        return;
    }
    if (tool_ == Tool::Select) {
        if (const int now = preview_ ? 0 : ItemAt(cursor_); now != hovered_) {
            hovered_ = now;
            Redraw();
        }
        return;
    }
    hovered_ = 0;
    hoveredAnchor_.reset();
    const View* view = ToolView() ? ToolView() : ViewAt(cursor_);
    if (toolView_ == 0 && view) {
        hovered_ = view->id;
    }
    if (tool_ == Tool::Dimension || (tool_ == Tool::Auxiliary && clicks_.empty()) || ((tool_ == Tool::Leader || PlacesSymbol(tool_)) && clicks_.empty()) ||
        (tool_ == Tool::HoleTable && toolView_ != 0 && clicks_.empty())) {
        hoveredAnchor_ = view && picked_.size() < 2 ? AnchorAt(*view, cursor_) : std::nullopt;
    } else if (view && (SetOf(tool_) || CenterOf(tool_))) {
        hoveredAnchor_ = AnchorAt(*view, cursor_);
    } else if (view && MeasuresFeature(tool_) && !BuildFeatureNote(cursor_)) {
        hoveredAnchor_ = FeatureAt(*view, cursor_);
    }
    UpdatePreview(cursor_);
    Redraw();
}

void DrawingCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        panFrom_.reset();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    Release(event->position());
}

void DrawingCanvas::Release(const QPointF& position) {
    if (placing_) {
        ReleasePlacing();
        return;
    }
    pressed_.reset();
    if (std::exchange(dragging_, false)) {
        const Vec2 at = FromScreen(position);
        Edit(tr("Move"), [&](Drawing&, Sheet& sheet) { DragTo(sheet, at); });
    }
}

void DrawingCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        FitAll();
        return;
    }
    if (tool_ != Tool::Select || placing_) {
        mousePressEvent(event); // Two quick clicks are two clicks.
        return;
    }
    if (event->button() == Qt::LeftButton) {
        OpenAt(event->position());
    }
}

void DrawingCanvas::OpenAt(const QPointF& position) {
    if (preview_) {
        return;
    }
    const Vec2 at = FromScreen(position);
    if (const int id = ItemAt(at); id != 0) {
        emit EditRequested(id);
        return;
    }
    const auto [low, high] = drawing::TitleBlockArea(CurrentSheet());
    if (at.u > low.u && at.v > low.v && at.u < high.u && at.v < high.v) {
        emit EditRequested(0);
    }
}

void DrawingCanvas::wheelEvent(QWheelEvent* event) {
    ZoomAt(event->position(), std::pow(1.0015, event->angleDelta().y()));
}

void DrawingCanvas::ZoomAt(const QPointF& at, double factor) {
    const double next = std::clamp(scale_ * factor, 0.1, 200.0);
    origin_ = at - (at - origin_) * (next / scale_);
    scale_ = next;
    fitted_ = false;
    Redraw();
}

// --- Touch ---

void DrawingCanvas::SetByTouch(bool on) {
    byTouch_ = on;
    if (fitted_) {
        FitAll();
    }
}

void DrawingCanvas::Tap(const QPointF& at) {
    if (placing_) {
        PressPlacing(at);
        ReleasePlacing();
        return;
    }
    if (tool_ == Tool::Select) {
        if (!preview_) {
            SelectItem(ItemAt(FromScreen(at)));
        }
        return;
    }
    cursor_ = FromScreen(at);
    Click(cursor_);
    ForgetHover();
}

void DrawingCanvas::DoubleTap(const QPointF& at) {
    if (tool_ == Tool::Select) {
        OpenAt(at);
    } else {
        Tap(at); // Two quick taps are two taps.
    }
}

void DrawingCanvas::DragStart(const QPointF& at) {
    if (placing_) {
        const auto frames = FramesOfPlacing();
        if (std::any_of(frames.begin(), frames.end(), [&](const QRectF& frame) { return frame.contains(at); })) {
            PressPlacing(at);
        } else {
            panFrom_ = at;
        }
    } else if (tool_ != Tool::Select) {
        Move(at); // Shows what lifting the finger will do.
    } else if (!preview_ && ItemAt(FromScreen(at)) != 0) {
        Press(at);
    } else {
        panFrom_ = at;
    }
}

void DrawingCanvas::DragMove(const QPointF& at) {
    if (panFrom_) {
        PanBy(at - *panFrom_);
        panFrom_ = at;
    } else {
        Move(at);
    }
}

void DrawingCanvas::DragEnd(const QPointF& at) {
    if (std::exchange(panFrom_, std::nullopt)) {
        return;
    }
    if (placing_) {
        ReleasePlacing();
        return;
    }
    if (tool_ == Tool::Select) {
        Release(at);
    } else {
        Tap(at);
    }
}

void DrawingCanvas::DragCancel(const QPointF&) {
    panFrom_.reset();
    pressed_.reset();
    ReleasePlacing();
    if (std::exchange(dragging_, false)) {
        SetPreview(std::nullopt);
    }
    ForgetHover();
}

void DrawingCanvas::ForgetHover() {
    hovered_ = 0;
    hoveredAnchor_.reset();
    Redraw();
}

void DrawingCanvas::keyPressEvent(QKeyEvent* event) {
    if (KeyWhilePlacing(event->key())) {
        return;
    }
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!FinishTool()) {
            QWidget::keyPressEvent(event);
        }
        return;
    case Qt::Key_Escape:
        Cancel();
        return;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        DeleteSelected();
        return;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
}

void DrawingCanvas::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (fitted_) {
        FitAll();
    }
    PlaceProgress();
}

} // namespace spark3d::ui::desktop
