#include "sketch_canvas.hpp"

#include "sketch_canvas_parts.hpp"

#include <QLineEdit>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using document::SketchConstraintKind;
using kernel::Vec2;
using kernel::Vec3;
using sketch::EditError;

SketchCanvas::SketchCanvas(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sketchCanvas"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(200, 150);
    camera_.parallelProjection = true;
}

void SketchCanvas::Open(document::SketchData sketch, const kernel::Plane3& plane,
                        std::vector<sketch::ProjectedEdge2D> model, std::vector<Vec3> around, bool fromBehind) {
    const bool keepsRelations = editor_.KeepsRelations(); // A setting, not a part of the sketch
    editor_ = sketch::SketchEditor(std::move(sketch));
    editor_.SetKeepRelations(keepsRelations);
    plane_ = plane;
    fromBehind_ = fromBehind;
    model_ = std::move(model);
    datums_.clear();
    around_ = std::move(around);
    lensSize_ = {};
    selection_ = {};
    hover_ = {};
    marks_ = {};
    freshSize_ = 0;
    if (sizeBox_) {
        CloseSizeBox();
    }
    EndShape();
    tool_ = Tool::Select;
    construction_ = false;
    fitted_ = false;
}

void SketchCanvas::AfterEdit() {
    DropMissingSelection();
    update();
    emit Changed();
}

void SketchCanvas::DropMissingSelection() {
    const auto& drawn = editor_.Data();
    std::erase_if(selection_.points, [&](int id) { return !document::FindPoint(drawn, id); });
    std::erase_if(selection_.curves, [&](int id) { return !document::FindCurve(drawn, id); });
    std::erase_if(selection_.constraints, [&](int id) {
        return std::none_of(drawn.constraints.begin(), drawn.constraints.end(),
                            [&](const auto& c) { return c.id == id; });
    });
}

bool SketchCanvas::Done(const EditError& error) {
    AfterEdit();
    if (!error.empty()) {
        emit Message(QString::fromStdString(error));
        return false;
    }
    return true;
}

void SketchCanvas::SetTool(Tool tool) {
    tool_ = tool;
    EndShape();
    draggedPoint_ = 0;
    hover_ = {};
    if (tool != Tool::Select && tool != Tool::Dimension && tool != Tool::Constrain) {
        selection_ = {};
    }
    switch (tool) {
    case Tool::Select: emit Message(tr("Click to select. Drag a point to move it.")); break;
    case Tool::Point: emit Message(tr("Click where to put points, for example for holes.")); break;
    case Tool::Text: emit Message(tr("Click where the text starts.")); break;
    case Tool::ControlSpline: emit Message(tr("Click the points that pull the spline towards them. Double-click the last one.")); break;
    case Tool::Spline: emit Message(tr("Click the points of the spline. Double-click the last one.")); break;
    case Tool::Project: emit Message(tr("Click a face to project all of its edges, or click an edge, an axis, a plane or a point. The model browser has the planes and axes too.")); break;
    case Tool::Trim: emit Message(tr("Click the piece to remove.")); break;
    case Tool::Extend: emit Message(tr("Click near the end to extend.")); break;
    case Tool::Split: emit Message(tr("Click where to split the line or arc.")); break;
    case Tool::Fillet: emit Message(tr("Click the corners to round. Press Esc to stop.")); break;
    case Tool::Chamfer: emit Message(tr("Click the corners to cut. Press Esc to stop.")); break;
    case Tool::Dimension: emit Message(tr("Click what to measure, or two things to measure between them. Then click where the size goes.")); break;
    case Tool::Constrain: break; // The command says what it needs.
    default: emit Message(Prompt()); break; // The shapes
    }
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
    emit ToolChanged();
}

bool SketchCanvas::CancelTool() {
    if (sizeBox_ && sizeBox_->isVisible()) {
        CloseSizeBox(); // Leaves the size as it was.
        setFocus();
        return true;
    }
    if (HasTyped() && !clicks_.empty()) {
        typed_.clear();
        update();
        return true;
    }
    if (!clicks_.empty()) {
        EndShape();
        update();
        return true;
    }
    if (tool_ != Tool::Select) {
        if (tool_ == Tool::Dimension || tool_ == Tool::Constrain) {
            selection_ = {};
        }
        SetTool(Tool::Select);
        return true;
    }
    if (!selection_.Empty()) {
        ClearSelection();
        return true;
    }
    return false;
}

void SketchCanvas::ClearSelection() {
    selection_ = {};
    update();
}

// --- Drawing ---

int SketchCanvas::PlacePoint(const Snap& snap) {
    if (!snap.origin) {
        return editor_.PointFor(snap);
    }
    const int point = editor_.AddPoint({});
    editor_.TryConstrain({0, SketchConstraintKind::Coincident, {point, editor_.OriginPoint()}, {}, 0.0, false});
    return point;
}

bool SketchCanvas::CutCorners(const std::vector<int>& points, bool round) {
    return Done(editor_.Edit([&]() -> EditError {
        for (const int point : points) {
            auto error = round ? editor_.FilletCorner(point, cornerSize_) : editor_.ChamferCorner(point, cornerSize_);
            if (!error.empty()) {
                return error;
            }
        }
        return {};
    }));
}

void SketchCanvas::FinishSpline() {
    const auto clicks = std::exchange(clicks_, {});
    if (clicks.size() < 2) {
        update();
        return;
    }
    Done(editor_.Edit([&]() -> EditError {
        std::vector<int> through;
        for (std::size_t i = 0; i < clicks.size(); ++i) {
            // Clicking the first point again closes the curve.
            const bool closes = i > 2 && i + 1 == clicks.size() &&
                                Pixels(clicks[i].at, clicks[0].at) < kPointReach;
            through.push_back(closes ? through.front() : editor_.PointFor(clicks[i]));
        }
        tool_ == Tool::ControlSpline ? editor_.AddControlSpline(through, construction_) : editor_.AddSpline(through, construction_);
        return {};
    }));
}

void SketchCanvas::ProjectAt(const QPointF& screen) {
    const Hover found = ProjectableAt(screen);
    const auto& edges = found.edges;
    if (found.datum) {
        ProjectDatum(datums_[*found.datum]);
        return;
    }
    if (edges.empty()) {
        const Axis axis = found.axis;
        if (axis == Axis::None) {
            emit Message(tr("There is no face, edge, axis or plane of the model here."));
        } else {
            Done(editor_.Edit([&]() -> EditError {
                axis == Axis::Origin ? editor_.OriginPoint() : editor_.AxisLine(axis == Axis::Second);
                return {};
            }));
            emit Message(axis == Axis::Origin ? tr("Projected the origin.") : tr("Projected the axis. It can carry constraints now."));
        }
        return;
    }
    int done = 0;
    const bool isDone = Done(editor_.Edit([&]() -> EditError {
        EditError first;
        for (const std::size_t i : edges) {
            const auto error = editor_.Project(model_[i]);
            done += error.empty() ? 1 : 0;
            first = first.empty() ? error : first;
        }
        return done > 0 ? EditError() : first;
    }));
    if (!isDone) {
        return;
    }
    const auto& edge = model_[edges.front()];
    emit Message(edges.size() > 1      ? tr("Projected %1 edges of the face. They are only references: draw on them to cut or add material.").arg(done)
                 : edge.edgeId.empty() ? tr("Copied an edge of another part. It does not follow that part.")
                                       : tr("Projected edge %1. It is only a reference: draw on it to cut or add material.").arg(QString::fromStdString(edge.edgeId)));
}

void SketchCanvas::Click(const QPointF& screen) {
    if (tool_ != Tool::Select && !ToSketch(screen)) {
        emit Message(tr("The sketch is seen from the side here. Turn the view to it first, for example with Look At."));
        return;
    }
    if (CurrentShape()) {
        TakeClick(screen);
        return;
    }
    const bool draws = tool_ == Tool::Point || tool_ == Tool::Text || IsSplineTool();
    Snap snap = draws ? SnapAt(screen) : PickAt(screen);
    if (snap.origin && (tool_ == Tool::Dimension || tool_ == Tool::Constrain)) {
        Done(editor_.Edit([&]() -> EditError {
            snap.point = editor_.OriginPoint();
            return {};
        }));
    }
    switch (tool_) {
    case Tool::Select:
        ClickSelect(screen);
        return;
    case Tool::Dimension:
        ClickDimension(snap);
        break;
    case Tool::Constrain:
        if (snap.point != 0) {
            Toggle(selection_.points, snap.point);
        } else if (snap.curve != 0) {
            Toggle(selection_.curves, snap.curve);
        }
        if (snap.point != 0 || snap.curve != 0) {
            emit Picked();
        }
        break;
    case Tool::Point:
        if (snap.point == 0) {
            Done(editor_.Edit([&]() -> EditError {
                PlacePoint(snap);
                return {};
            }));
        }
        break;
    case Tool::Text:
        emit TextPlaced([this, snap]() { return editor_.PointFor(snap); });
        break;
    case Tool::Fillet:
    case Tool::Chamfer:
        if (snap.point == 0) {
            emit Message(tr("Click a corner where two lines meet."));
        } else {
            CutCorners({snap.point}, tool_ == Tool::Fillet);
        }
        break;
    case Tool::Spline:
    case Tool::ControlSpline:
        if (clicks_.empty() || Pixels(clicks_.back().at, snap.at) >= 2.0) {
            clicks_.push_back(snap);
        }
        if (clicks_.size() > 3 && Pixels(clicks_.back().at, clicks_.front().at) < kPointReach) {
            FinishSpline();
        }
        break;
    case Tool::Project:
        ProjectAt(screen);
        break;
    case Tool::Trim:
    case Tool::Extend:
    case Tool::Split: {
        const int curve = CurveAt(screen);
        if (curve == 0) {
            emit Message(tr("Click on a curve."));
            break;
        }
        const Vec2 at = *ToSketch(screen);
        Done(tool_ == Tool::Trim     ? editor_.Trim(curve, at)
             : tool_ == Tool::Extend ? editor_.Extend(curve, at)
                                     : editor_.Split(curve, at));
        break;
    }
    default:
        break; // The shapes
    }
    update();
}

void SketchCanvas::SetConstraintsShown(bool on) {
    constraintsShown_ = on;
    if (!on) { // What is not in sight must not be deleted by accident.
        std::erase_if(selection_.constraints, [this](int id) {
            const auto& all = editor_.Data().constraints;
            return std::any_of(all.begin(), all.end(), [id](const auto& c) { return c.id == id && !document::IsDimension(c.kind); });
        });
    }
    update();
}

void SketchCanvas::SetOpenEndsShown(bool on) {
    openEndsShown_ = on;
    update();
}

} // namespace spark3d::ui::desktop
