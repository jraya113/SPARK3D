// Mouse, fingers and keys in the open sketch.
#include "sketch_canvas.hpp"

#include "sketch_canvas_parts.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QKeyEvent>
#include <QMouseEvent>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using kernel::Vec2;

namespace {

constexpr double kFingerReach = 14.0; // Around the text of a dimension
constexpr double kDragStart = 4.0;

} // namespace

void SketchCanvas::mousePressEvent(QMouseEvent* event) {
    fitted_ = true;
    snapsPaused_ = event->modifiers() & Qt::ControlModifier;
    if (event->button() == Qt::LeftButton && TakeSizeName(event->position())) {
        return;
    }
    setFocus();
    if (event->button() == Qt::LeftButton && ChooseSize(event->position())) {
        return;
    }
    cursor_ = event->position();
    if (event->button() == Qt::MiddleButton) {
        if (view_) {
            viewDrag_ = true;
            PassToView(event);
        } else {
            panFrom_ = event->position();
        }
        return;
    }
    if (event->button() == Qt::RightButton) {
        if (IsSplineTool() && clicks_.size() > 1) {
            FinishSpline();
        } else if (!CancelTool()) {
            emit MenuRequested(event->globalPosition().toPoint());
        }
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    Press(event->position());
}

void SketchCanvas::Press(const QPointF& at) {
    if (view_) {
        view_->FinishTurn(); // Draw where the person sees the sketch end up.
    }
    cursor_ = pressed_ = at;
    if (tool_ != Tool::Select) {
        Click(at);
        return;
    }
    // Decide between a click and a drag when the mouse moves or is released.
    dragging_ = false;
    draggedSize_ = 0;
    draggedPoint_ = 0;
    for (const auto& label : Labels()) {
        if (label.isDimension && label.box.contains(at)) {
            draggedSize_ = label.constraint;
            return;
        }
    }
    draggedPoint_ = PickAt(at).point;
    if (draggedPoint_ == 0) {
        boxFrom_ = at;
    }
}

void SketchCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (viewDrag_) {
        cursor_ = event->position();
        PassToView(event);
    } else if (panFrom_) {
        cursor_ = event->position();
        PanBy(cursor_ - *panFrom_);
        panFrom_ = cursor_;
    } else {
        snapsPaused_ = event->modifiers() & Qt::ControlModifier;
        if (event->buttons() == Qt::NoButton) {
            HoverOver(event->position());
        }
        Move(event->position(), event->buttons() & Qt::LeftButton);
    }
}

void SketchCanvas::Move(const QPointF& at, bool pressed) {
    cursor_ = at;
    if (pressed && tool_ == Tool::Select && (dragging_ || Distance(cursor_, pressed_) > kDragStart)) {
        dragging_ = true;
        const auto to = ToSketch(cursor_);
        const auto& all = editor_.Data().constraints;
        const auto size = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == draggedSize_; });
        if (draggedSize_ != 0 && to && size != all.end()) {
            const Vec2 middle = MiddleOf(*size);
            editor_.PlaceDimension(draggedSize_, {to->u - middle.u, to->v - middle.v});
            emit Changed();
        } else if (draggedPoint_ != 0 && to) {
            const auto error = editor_.MovePoint(draggedPoint_, *to);
            if (error.empty()) {
                emit Changed();
            } else {
                emit Message(QString::fromStdString(error));
            }
        }
    } else if (pressed) {
        TryArcDrag();
    }
    update();
}

void SketchCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        panFrom_.reset();
        if (std::exchange(viewDrag_, false) && view_) {
            PassToView(event);
        }
        return;
    }
    if (event->button() == Qt::LeftButton) {
        Release(event->position());
    }
}

void SketchCanvas::Release(const QPointF& at) {
    if (tool_ != Tool::Select) {
        if (arcDrag_) {
            Click(at);
            arcDrag_ = false; // After an arc that failed, lines go on.
            options_.square = false;
            update();
        }
        return;
    }
    if (!dragging_) {
        ClickSelect(at);
    } else if (draggedPoint_ != 0 || draggedSize_ != 0) {
        editor_.EndMove();
    } else if (boxFrom_) {
        SelectWithin(QRectF(*boxFrom_, at).normalized());
    }
    boxFrom_.reset();
    dragging_ = false;
    draggedPoint_ = 0;
    draggedSize_ = 0;
    update();
}

void SketchCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        DoubleTap(event->position());
    } else if (event->button() == Qt::MiddleButton) {
        FitAll();
    }
}

void SketchCanvas::DoubleTap(const QPointF& at) {
    if (IsSplineTool()) {
        FinishSpline(); // The first click of the pair has already added the point.
        return;
    }
    if (tool_ == Tool::Line) {
        CancelTool();
        return;
    }
    if (nameTaker_) {
        return; // The panel stays open, and it has the name from the first tap.
    }
    if (tool_ != Tool::Select) {
        Press(at); // Two quick clicks are two clicks.
        return;
    }
    for (const auto& label : Labels()) {
        if (label.isDimension && label.box.contains(at)) {
            selection_ = {};
            if (isVisible()) {
                EditSize(label.constraint);
            } else {
                emit DimensionActivated(label.constraint);
            }
            return;
        }
    }
    if (const auto* text = TextAt(at)) {
        selection_ = {};
        emit TextActivated(text->id);
        return;
    }
    const auto* curve = document::FindCurve(editor_.Data(), CurveAt(at));
    if (curve && !curve->equation.Empty()) {
        selection_ = {};
        emit EquationActivated(curve->id);
        return;
    }
    for (const auto& image : editor_.Data().images) {
        if (curve && image.line == curve->id) {
            selection_ = {};
            emit ImageActivated(image.id);
            return;
        }
    }
}

// --- Touch ---

void SketchCanvas::Tap(const QPointF& at) {
    fitted_ = true;
    if (TakeSizeName(at, kFingerReach)) {
        update();
        return;
    }
    Press(at);
    Release(at);
}

void SketchCanvas::DragStart(const QPointF& at) {
    fitted_ = true;
    if (view_) {
        view_->FinishTurn();
    }
    // A spline takes many points, and the other tools change what is under the finger.
    const auto shape = ShapeOf(tool_);
    drawingByDrag_ = shape && sketch::ClicksOf(*shape) == 2;
    if (drawingByDrag_) {
        EndShape(); // A drag always draws a whole new shape.
        Click(at);
        cursor_ = at;
    } else if (tool_ == Tool::Select) {
        Press(at);
    }
}

void SketchCanvas::DragMove(const QPointF& at) {
    Move(at, true);
}

void SketchCanvas::DragEnd(const QPointF& at) {
    cursor_ = at;
    if (drawingByDrag_) {
        Click(at);
        EndShape();
        drawingByDrag_ = false;
        update();
    } else if (tool_ == Tool::Select) {
        Move(at, true);
        Release(at);
    } else {
        Click(at);
    }
}

void SketchCanvas::DragCancel(const QPointF& at) {
    if (tool_ == Tool::Select) {
        DragEnd(at);
        return;
    }
    EndShape();
    drawingByDrag_ = false;
    update();
}

bool SketchCanvas::event(QEvent* event) {
    // While a shape is drawn, digits go to its sizes instead of to shortcuts, and Tab goes to the next size.
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        auto& key = static_cast<QKeyEvent&>(*event);
        if (TakesKey(key)) {
            if (event->type() == QEvent::KeyPress) {
                TypeKey(key);
            }
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void SketchCanvas::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && !selection_.Empty()) {
        Done(editor_.Remove(selection_));
    } else if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && IsSplineTool()) {
        FinishSpline();
    } else {
        QWidget::keyPressEvent(event);
    }
}

} // namespace spark3d::ui::desktop
