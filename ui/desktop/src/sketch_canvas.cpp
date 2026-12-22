#include "sketch_canvas.hpp"

#include "theme.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>

namespace spark3d::ui::desktop {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;
using sketch::EditError;

constexpr double kPointReach = 9.0; // Pixels
constexpr double kCurveReach = 7.0;
constexpr double kDragStart = 4.0;
constexpr double kStraightDegrees = 3.0;
constexpr double kDimensionGap = 26.0;

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}
double Distance(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}
Vec2 Middle(const Vec2& a, const Vec2& b) {
    return {0.5 * (a.u + b.u), 0.5 * (a.v + b.v)};
}
Vec2 FootOnLine(const Vec2& a, const Vec2& b, const Vec2& p) {
    const double du = b.u - a.u;
    const double dv = b.v - a.v;
    const double t = ((p.u - a.u) * du + (p.v - a.v) * dv) / std::max(du * du + dv * dv, 1.0e-12);
    return {a.u + t * du, a.v + t * dv};
}

/// The nearest place on a polyline through `samples`.
Vec2 NearestOn(const std::vector<Vec2>& samples, const Vec2& at) {
    Vec2 best = samples.front();
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const Vec2& a = samples[i - 1];
        const Vec2& b = samples[i];
        Vec2 foot = FootOnLine(a, b, at);
        const double along = (foot.u - a.u) * (b.u - a.u) + (foot.v - a.v) * (b.v - a.v);
        const double length = Distance(a, b);
        if (along < 0.0) {
            foot = a;
        } else if (along > length * length) {
            foot = b;
        }
        if (Distance(foot, at) < Distance(best, at)) {
            best = foot;
        }
    }
    return best;
}

double DistanceToLine(const Vec2& a, const Vec2& b, const Vec2& p) {
    return Distance(FootOnLine(a, b, p), p);
}

/// The arc from `start` over `middle` to `end`, or a line while they lie on one.
ProfileCurve ArcThrough(const Vec2& start, const Vec2& middle, const Vec2& end) {
    sketch::SketchEditor arc;
    if (!arc.AddArcThrough(start, middle, end).empty()) {
        return {SketchCurveKind::Line, {start, end}, 0.0};
    }
    return document::GeometryOf(arc.Data(), arc.Data().curves.front());
}

ProfileCurve ShapeOf(const sketch::ProjectedEdge2D& edge) {
    switch (edge.kind) {
    case sketch::ProjectedCurveKind::Line: return {SketchCurveKind::Line, {edge.start, edge.end}, 0.0};
    case sketch::ProjectedCurveKind::Arc: return {SketchCurveKind::Arc, {edge.center, edge.start, edge.end}, 0.0};
    case sketch::ProjectedCurveKind::Circle: return {SketchCurveKind::Circle, {edge.center}, edge.radius};
    case sketch::ProjectedCurveKind::Polyline: return {SketchCurveKind::Spline, edge.points, 0.0};
    case sketch::ProjectedCurveKind::Point: break;
    }
    return {SketchCurveKind::Line, {}, 0.0};
}

QString Glyph(SketchConstraintKind kind) {
    switch (kind) {
    case SketchConstraintKind::Horizontal: return QStringLiteral("H");
    case SketchConstraintKind::Vertical: return QStringLiteral("V");
    case SketchConstraintKind::Parallel: return QStringLiteral("//");
    case SketchConstraintKind::Perpendicular: return QStringLiteral("L");
    case SketchConstraintKind::Tangent: return QStringLiteral("T");
    case SketchConstraintKind::Concentric: return QStringLiteral("O");
    case SketchConstraintKind::Equal: return QStringLiteral("=");
    case SketchConstraintKind::Symmetric: return QStringLiteral("S");
    case SketchConstraintKind::Coincident:
    case SketchConstraintKind::PointOnCurve: return QStringLiteral("+");
    default: return {};
    }
}

bool Contains(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

void Toggle(std::vector<int>& ids, int id) {
    if (std::erase(ids, id) == 0) {
        ids.push_back(id);
    }
}

} // namespace

SketchCanvas::SketchCanvas(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sketchCanvas"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(200, 150);
}

void SketchCanvas::Open(document::SketchData sketch, std::vector<sketch::ProjectedEdge2D> model) {
    editor_ = sketch::SketchEditor(std::move(sketch));
    model_ = std::move(model);
    selection_ = {};
    clicks_.clear();
    tool_ = Tool::Select;
    construction_ = false;
    FitAll();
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
    clicks_.clear();
    draggedPoint_ = 0;
    if (tool != Tool::Select) {
        selection_ = {};
    }
    switch (tool) {
    case Tool::Select: emit Message(tr("Click to select. Drag a point to move it.")); break;
    case Tool::Line: emit Message(tr("Click the start of the line.")); break;
    case Tool::Circle: emit Message(tr("Click the center of the circle.")); break;
    case Tool::Arc: emit Message(tr("Click the center of the arc, then its start and its end.")); break;
    case Tool::ArcThrough: emit Message(tr("Click the start of the arc, its end, and a point between them.")); break;
    case Tool::Rect: emit Message(tr("Click two opposite corners.")); break;
    case Tool::Polygon: emit Message(tr("Click the center of the polygon, then a corner.")); break;
    case Tool::Slot: emit Message(tr("Click the centers of both ends, then a point on the side.")); break;
    case Tool::Ellipse: emit Message(tr("Click the center, the end of one axis, then a point at the other width.")); break;
    case Tool::Point: emit Message(tr("Click where to put points, for example for holes.")); break;
    case Tool::Text: emit Message(tr("Click where the text starts.")); break;
    case Tool::Spline: emit Message(tr("Click the points of the spline. Double-click the last one.")); break;
    case Tool::Project: emit Message(tr("Click a grey edge of the model to project it.")); break;
    case Tool::Trim: emit Message(tr("Click the piece to remove.")); break;
    case Tool::Extend: emit Message(tr("Click near the end to extend.")); break;
    case Tool::Split: emit Message(tr("Click where to split the line or arc.")); break;
    case Tool::Fillet: emit Message(tr("Click the corners to round. Press Esc to stop.")); break;
    case Tool::Chamfer: emit Message(tr("Click the corners to cut. Press Esc to stop.")); break;
    }
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    update();
    emit ToolChanged();
}

bool SketchCanvas::CancelTool() {
    if (!clicks_.empty()) {
        clicks_.clear();
        update();
        return true;
    }
    if (tool_ != Tool::Select) {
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

// --- View ---

QPointF SketchCanvas::ToScreen(const Vec2& at) const {
    return {0.5 * width() + (at.u - center_.u) * scale_, 0.5 * height() - (at.v - center_.v) * scale_};
}

Vec2 SketchCanvas::ToSketch(const QPointF& at) const {
    return {center_.u + (at.x() - 0.5 * width()) / scale_, center_.v - (at.y() - 0.5 * height()) / scale_};
}

void SketchCanvas::FitAll() {
    double low[2] = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    double high[2] = {std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    const auto include = [&](const ProfileCurve& curve) {
        for (const auto& p : kernel::SampleCurve(curve, 24)) {
            low[0] = std::min(low[0], p.u);
            low[1] = std::min(low[1], p.v);
            high[0] = std::max(high[0], p.u);
            high[1] = std::max(high[1], p.v);
        }
    };
    for (const auto& curve : editor_.Data().curves) {
        include(document::GeometryOf(editor_.Data(), curve));
    }
    for (const auto& text : editor_.Data().texts) {
        for (const auto& curve : document::OutlinesOf(editor_.Data(), text)) {
            include(curve);
        }
    }
    for (const auto& point : document::LoosePointsOf(editor_.Data())) {
        include({SketchCurveKind::Line, {point, point}, 0.0});
    }
    for (const auto& edge : model_) {
        include(ShapeOf(edge));
    }
    if (low[0] > high[0]) {
        center_ = {};
        scale_ = std::max(1.0, std::min(width(), height()) / 120.0);
    } else {
        center_ = {0.5 * (low[0] + high[0]), 0.5 * (low[1] + high[1])};
        const double wide = std::max(high[0] - low[0], 1.0);
        const double tall = std::max(high[1] - low[1], 1.0);
        scale_ = std::clamp(0.75 * std::min(width() / wide, height() / tall), 1.0e-3, 1.0e4);
    }
    update();
}

void SketchCanvas::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!fitted_) {
        FitAll();
    }
}

void SketchCanvas::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!fitted_) {
        FitAll();
    }
}

void SketchCanvas::wheelEvent(QWheelEvent* event) {
    ZoomAt(event->position(), std::pow(1.0015, event->angleDelta().y()));
    event->accept();
}

void SketchCanvas::ZoomAt(const QPointF& at, double factor) {
    fitted_ = true;
    const Vec2 before = ToSketch(at);
    scale_ = std::clamp(scale_ * factor, 1.0e-3, 1.0e4);
    const Vec2 after = ToSketch(at);
    center_ = {center_.u + before.u - after.u, center_.v + before.v - after.v};
    update();
}

void SketchCanvas::PanBy(const QPointF& distance) {
    fitted_ = true;
    center_.u -= distance.x() / scale_;
    center_.v += distance.y() / scale_;
    update();
}

// --- Picking ---

int SketchCanvas::CurveAt(const QPointF& screen) const {
    const Vec2 at = ToSketch(screen);
    int nearest = 0;
    double reach = reach_ * kCurveReach / scale_;
    for (const auto& curve : editor_.Data().curves) {
        const auto samples = kernel::SampleCurve(document::GeometryOf(editor_.Data(), curve), 96);
        const double distance = Distance(NearestOn(samples, at), at);
        if (distance < reach) {
            reach = distance;
            nearest = curve.id;
        }
    }
    return nearest;
}

SketchCanvas::Snap SketchCanvas::SnapAt(const QPointF& screen) const {
    Snap snap;
    snap.at = ToSketch(screen);
    double reach = reach_ * kPointReach / scale_;
    for (const auto& point : editor_.Data().points) {
        const double distance = Distance(point.at, ToSketch(screen));
        if (distance < reach) {
            reach = distance;
            snap = {point.at, point.id, 0};
        }
    }
    if (snap.point != 0) {
        return snap;
    }
    if (const int id = CurveAt(screen); id != 0) {
        const auto shape = document::GeometryOf(editor_.Data(), *document::FindCurve(editor_.Data(), id));
        snap.curve = id;
        if (shape.kind == SketchCurveKind::Circle || shape.kind == SketchCurveKind::Arc) {
            const double radius = shape.kind == SketchCurveKind::Circle
                                      ? shape.radius
                                      : Distance(shape.points[0], shape.points[1]);
            const double angle = std::atan2(snap.at.v - shape.points[0].v, snap.at.u - shape.points[0].u);
            snap.at = {shape.points[0].u + radius * std::cos(angle), shape.points[0].v + radius * std::sin(angle)};
        } else {
            snap.at = NearestOn(kernel::SampleCurve(shape, 400), snap.at);
        }
    } else if (Distance(ToScreen({}), screen) < reach_ * kPointReach) {
        snap.at = {}; // The origin of the sketch
    }
    return snap;
}

SketchCanvas::Snap SketchCanvas::Straightened(const Snap& end) const {
    Snap out = end;
    if (clicks_.empty() || end.point != 0 || end.curve != 0) {
        return out;
    }
    const Vec2& start = clicks_.back().at;
    const double limit = std::tan(kStraightDegrees * std::numbers::pi / 180.0);
    const double du = std::abs(end.at.u - start.u);
    const double dv = std::abs(end.at.v - start.v);
    if (dv < du * limit) {
        out.at.v = start.v;
    } else if (du < dv * limit) {
        out.at.u = start.u;
    }
    return out;
}

QPainterPath SketchCanvas::PathOf(const document::SketchText& text) const {
    QPainterPath path;
    for (const auto& curve : document::OutlinesOf(editor_.Data(), text)) {
        const auto samples = kernel::SampleCurve(curve, 8);
        const QPointF start = ToScreen(samples.front());
        if (path.elementCount() == 0 || Distance(path.currentPosition(), start) > 1.0e-3) {
            path.moveTo(start);
        }
        for (std::size_t i = 1; i < samples.size(); ++i) {
            path.lineTo(ToScreen(samples[i]));
        }
    }
    return path;
}

const document::SketchText* SketchCanvas::TextAt(const QPointF& screen) const {
    for (const auto& text : editor_.Data().texts) {
        if (PathOf(text).boundingRect().contains(screen)) {
            return &text;
        }
    }
    return nullptr;
}

// --- Drawing ---

int SketchCanvas::Place(const Snap& snap) {
    if (snap.point != 0) {
        return snap.point;
    }
    const int point = editor_.AddPoint(snap.at);
    if (snap.curve != 0) {
        editor_.TryConstrain({0, SketchConstraintKind::PointOnCurve, {point}, {snap.curve}, 0.0, false});
    }
    return point;
}

void SketchCanvas::DrawnShape(const std::function<EditError()>& draw) {
    const auto clicks = std::exchange(clicks_, {});
    Done(editor_.Edit([&]() -> EditError {
        const int firstNew = editor_.Data().nextId;
        if (auto error = draw(); !error.empty()) {
            return error;
        }
        const auto drawn = editor_.Data(); // The edits below change it.
        for (const auto& click : clicks) {
            if (click.point == 0 && click.curve == 0) {
                continue;
            }
            const auto point = std::find_if(drawn.points.begin(), drawn.points.end(), [&](const auto& p) {
                return p.id >= firstNew && Distance(p.at, click.at) < 1.0e-6;
            });
            if (point == drawn.points.end()) {
                continue;
            }
            click.point != 0
                ? editor_.TryConstrain({0, SketchConstraintKind::Coincident, {click.point, point->id}, {}, 0.0, false})
                : editor_.TryConstrain({0, SketchConstraintKind::PointOnCurve, {point->id}, {click.curve}, 0.0, false});
        }
        std::vector<int> solid;
        for (const auto& curve : drawn.curves) {
            if (curve.id >= firstNew && !curve.construction) {
                solid.push_back(curve.id);
            }
        }
        return construction_ ? editor_.ToggleConstruction(solid) : EditError{};
    }));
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

void SketchCanvas::DrawnLine(const Snap& end, bool chain) {
    const Snap start = clicks_.back();
    if (Distance(start.at, end.at) * scale_ < 2.0) {
        return;
    }
    int last = 0;
    const bool worked = Done(editor_.Edit([&]() -> EditError {
        const int a = Place(start);
        last = Place(end);
        const int line = editor_.AddLine(a, last, construction_);
        if (end.point == 0 && end.curve == 0 && end.at.v == start.at.v) {
            editor_.TryConstrain({0, SketchConstraintKind::Horizontal, {}, {line}, 0.0, false});
        } else if (end.point == 0 && end.curve == 0 && end.at.u == start.at.u) {
            editor_.TryConstrain({0, SketchConstraintKind::Vertical, {}, {line}, 0.0, false});
        }
        return {};
    }));
    clicks_.clear();
    if (worked && chain && end.point == 0) {
        // The next line continues here, until one ends on a point that was already there.
        clicks_.push_back({document::FindPoint(editor_.Data(), last)->at, last, 0});
        emit Message(tr("Click the end of the next line. Press Esc to stop."));
    }
}

void SketchCanvas::DrawnArc(const Snap& end) {
    const Vec2 center = clicks_[0].at;
    const Vec2 start = clicks_[1].at;
    const double radius = Distance(center, start);
    const double angle = std::atan2(end.at.v - center.v, end.at.u - center.u);
    Snap stop = end;
    if (end.point == 0) {
        stop = {{center.u + radius * std::cos(angle), center.v + radius * std::sin(angle)}, 0, 0};
    }
    const double turn = (start.u - center.u) * (stop.at.v - center.v) - (start.v - center.v) * (stop.at.u - center.u);
    Done(editor_.Edit([&]() -> EditError {
        const int c = Place(clicks_[0]);
        const int a = Place(clicks_[1]);
        const int b = Place(stop);
        if (a == b || a == c || b == c) {
            return tr("An arc needs three different points.").toStdString();
        }
        // The shorter way round, whichever end was clicked first.
        turn >= 0.0 ? editor_.AddArc(c, a, b, construction_) : editor_.AddArc(c, b, a, construction_);
        return {};
    }));
    clicks_.clear();
}

void SketchCanvas::DrawnRect(const Snap& end) {
    const Snap start = clicks_[0];
    if (std::abs(start.at.u - end.at.u) * scale_ < 2.0 || std::abs(start.at.v - end.at.v) * scale_ < 2.0) {
        return;
    }
    Done(editor_.Edit([&]() -> EditError {
        const int corners[4] = {Place(start), editor_.AddPoint({end.at.u, start.at.v}), Place(end),
                                editor_.AddPoint({start.at.u, end.at.v})};
        for (int i = 0; i < 4; ++i) {
            const int side = editor_.AddLine(corners[i], corners[(i + 1) % 4], construction_);
            editor_.TryConstrain({0, i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical,
                                  {}, {side}, 0.0, false});
        }
        return {};
    }));
    clicks_.clear();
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
                                Distance(clicks[i].at, clicks[0].at) * scale_ < kPointReach;
            through.push_back(closes ? through.front() : Place(clicks[i]));
        }
        editor_.AddSpline(through, construction_);
        return {};
    }));
}

void SketchCanvas::ProjectAt(const QPointF& screen) {
    const Vec2 at = ToSketch(screen);
    const sketch::ProjectedEdge2D* nearest = nullptr;
    double reach = reach_ * kPointReach / scale_;
    for (const auto& edge : model_) {
        const auto samples = kernel::SampleCurve(ShapeOf(edge), 96);
        if (samples.empty()) {
            continue;
        }
        const double distance = Distance(NearestOn(samples, at), at);
        if (distance < reach) {
            reach = distance;
            nearest = &edge;
        }
    }
    if (!nearest) {
        emit Message(tr("There is no edge of the model here."));
    } else if (Done(editor_.Project(*nearest))) {
        emit Message(tr("Projected edge %1.").arg(QString::fromStdString(nearest->edgeId)));
    }
}

void SketchCanvas::Click(const QPointF& screen) {
    const Snap snap = SnapAt(screen);
    switch (tool_) {
    case Tool::Select:
        ClickSelect(screen);
        return;
    case Tool::Line:
        if (clicks_.empty()) {
            clicks_.push_back(snap);
            emit Message(tr("Click the end of the line."));
        } else {
            DrawnLine(Straightened(snap), !drawingByDrag_);
        }
        break;
    case Tool::Circle:
        if (clicks_.empty()) {
            clicks_.push_back(snap);
            emit Message(tr("Click a point on the circle."));
        } else if (const double radius = Distance(clicks_[0].at, snap.at); radius * scale_ >= 2.0) {
            Done(editor_.Edit([&]() -> EditError {
                const int circle = editor_.AddCircle(Place(clicks_[0]), radius, construction_);
                if (snap.point != 0) {
                    editor_.TryConstrain({0, SketchConstraintKind::PointOnCurve, {snap.point}, {circle}, 0.0, false});
                }
                return {};
            }));
            clicks_.clear();
        }
        break;
    case Tool::Arc:
        if (clicks_.size() < 2) {
            if (clicks_.empty() || Distance(clicks_[0].at, snap.at) * scale_ >= 2.0) {
                clicks_.push_back(snap);
            }
        } else {
            DrawnArc(snap);
        }
        break;
    case Tool::Rect:
        if (clicks_.empty()) {
            clicks_.push_back(snap);
        } else {
            DrawnRect(snap);
        }
        break;
    case Tool::Polygon:
        if (clicks_.empty()) {
            clicks_.push_back(snap);
            emit Message(tr("Click a corner of the polygon."));
        } else if (Distance(clicks_[0].at, snap.at) * scale_ >= 2.0) {
            const Vec2 center = clicks_[0].at;
            clicks_.push_back(snap);
            DrawnShape([&]() { return editor_.AddPolygon(center, snap.at, sides_); });
        }
        break;
    case Tool::ArcThrough:
    case Tool::Slot:
    case Tool::Ellipse: {
        if (clicks_.size() < 2) {
            if (clicks_.empty() || Distance(clicks_[0].at, snap.at) * scale_ >= 2.0) {
                clicks_.push_back(snap);
            }
            break;
        }
        const Vec2 a = clicks_[0].at;
        const Vec2 b = clicks_[1].at;
        const double wide = DistanceToLine(a, b, snap.at);
        if (wide * scale_ < 2.0) {
            break; // Too flat to be meant
        }
        if (tool_ == Tool::ArcThrough) {
            DrawnShape([&]() { return editor_.AddArcThrough(a, snap.at, b); });
        } else if (tool_ == Tool::Slot) {
            DrawnShape([&]() { return editor_.AddSlot(a, b, wide); });
        } else {
            const auto clicks = clicks_;
            DrawnShape([&]() -> EditError {
                const int center = Place(clicks[0]);
                editor_.AddEllipse(center, Place(clicks[1]), wide);
                return {};
            });
        }
        break;
    }
    case Tool::Point:
        if (snap.point == 0) {
            Done(editor_.Edit([&]() -> EditError {
                Place(snap);
                return {};
            }));
        }
        break;
    case Tool::Text:
        emit TextPlaced([this, snap]() { return Place(snap); });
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
        if (clicks_.empty() || Distance(clicks_.back().at, snap.at) * scale_ >= 2.0) {
            clicks_.push_back(snap);
        }
        if (clicks_.size() > 3 && Distance(clicks_.back().at, clicks_.front().at) * scale_ < kPointReach) {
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
        const Vec2 at = ToSketch(screen);
        Done(tool_ == Tool::Trim     ? editor_.Trim(curve, at)
             : tool_ == Tool::Extend ? editor_.Extend(curve, at)
                                     : editor_.Split(curve, at));
        break;
    }
    }
    update();
}

void SketchCanvas::ClickSelect(const QPointF& screen) {
    for (const auto& label : Labels()) {
        if (label.box.contains(screen)) {
            Toggle(selection_.constraints, label.constraint);
            update();
            return;
        }
    }
    const Snap snap = SnapAt(screen);
    if (snap.point != 0) {
        Toggle(selection_.points, snap.point);
    } else if (snap.curve != 0) {
        Toggle(selection_.curves, snap.curve);
    } else if (const auto* text = TextAt(screen)) {
        Toggle(selection_.points, text->anchor);
    } else {
        selection_ = {};
    }
    update();
}

void SketchCanvas::SelectWithin(const QRectF& box) {
    selection_ = {};
    const auto& drawn = editor_.Data();
    for (const auto& curve : drawn.curves) {
        const auto samples = kernel::SampleCurve(document::GeometryOf(drawn, curve), 24);
        if (std::all_of(samples.begin(), samples.end(), [&](const auto& p) { return box.contains(ToScreen(p)); })) {
            selection_.curves.push_back(curve.id);
        }
    }
    update();
}

// --- Input ---

void SketchCanvas::mousePressEvent(QMouseEvent* event) {
    fitted_ = true;
    setFocus();
    cursor_ = event->position();
    if (event->button() == Qt::MiddleButton) {
        panFrom_ = event->position();
        return;
    }
    if (event->button() == Qt::RightButton) {
        if (tool_ == Tool::Spline && clicks_.size() > 1) {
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
    cursor_ = pressed_ = at;
    if (tool_ != Tool::Select) {
        Click(at);
        return;
    }
    // Decide between a click and a drag when the mouse moves or is released.
    dragging_ = false;
    draggedPoint_ = SnapAt(at).point;
    if (draggedPoint_ == 0) {
        boxFrom_ = at;
    }
}

void SketchCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (panFrom_) {
        cursor_ = event->position();
        PanBy(cursor_ - *panFrom_);
        panFrom_ = cursor_;
    } else {
        Move(event->position(), event->buttons() & Qt::LeftButton);
    }
}

void SketchCanvas::Move(const QPointF& at, bool pressed) {
    cursor_ = at;
    if (pressed && tool_ == Tool::Select && (dragging_ || Distance(cursor_, pressed_) > kDragStart)) {
        dragging_ = true;
        if (draggedPoint_ != 0) {
            const auto error = editor_.MovePoint(draggedPoint_, ToSketch(cursor_));
            if (error.empty()) {
                emit Changed();
            } else {
                emit Message(QString::fromStdString(error));
            }
        }
    }
    update();
}

void SketchCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        panFrom_.reset();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        Release(event->position());
    }
}

void SketchCanvas::Release(const QPointF& at) {
    if (tool_ != Tool::Select) {
        return;
    }
    if (!dragging_) {
        ClickSelect(at);
    } else if (draggedPoint_ != 0) {
        editor_.EndMove();
    } else if (boxFrom_) {
        SelectWithin(QRectF(*boxFrom_, at).normalized());
    }
    boxFrom_.reset();
    dragging_ = false;
    draggedPoint_ = 0;
    update();
}

void SketchCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        DoubleTap(event->position());
    }
}

void SketchCanvas::DoubleTap(const QPointF& at) {
    if (tool_ == Tool::Spline) {
        FinishSpline(); // The first click of the pair has already added the point.
        return;
    }
    if (tool_ == Tool::Line) {
        CancelTool();
        return;
    }
    if (tool_ != Tool::Select) {
        Press(at); // Two quick clicks are two clicks.
        return;
    }
    for (const auto& label : Labels()) {
        if (label.isDimension && label.box.contains(at)) {
            selection_ = {};
            emit DimensionActivated(label.constraint);
            return;
        }
    }
    if (const auto* text = TextAt(at)) {
        selection_ = {};
        emit TextActivated(text->id);
    }
}

// --- Touch ---

void SketchCanvas::Tap(const QPointF& at) {
    fitted_ = true;
    Press(at);
    Release(at);
}

void SketchCanvas::DragStart(const QPointF& at) {
    fitted_ = true;
    // A spline takes many points, and the other tools change what is under the finger.
    drawingByDrag_ = tool_ == Tool::Line || tool_ == Tool::Circle || tool_ == Tool::Rect ||
                     tool_ == Tool::Polygon;
    if (drawingByDrag_) {
        clicks_.clear(); // A drag always draws a whole new shape.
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
        clicks_.clear();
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
    clicks_.clear();
    drawingByDrag_ = false;
    update();
}

void SketchCanvas::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && !selection_.Empty()) {
        Done(editor_.Remove(selection_));
    } else if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && tool_ == Tool::Spline) {
        FinishSpline();
    } else {
        QWidget::keyPressEvent(event);
    }
}

// --- Painting ---

void SketchCanvas::DrawCurve(QPainter& painter, const ProfileCurve& curve) const {
    const auto samples = kernel::SampleCurve(curve, 72);
    if (samples.empty()) {
        return;
    }
    QPainterPath path(ToScreen(samples.front()));
    for (std::size_t i = 1; i < samples.size(); ++i) {
        path.lineTo(ToScreen(samples[i]));
    }
    painter.drawPath(path);
}

std::vector<SketchCanvas::Label> SketchCanvas::Labels() const {
    const auto& drawn = editor_.Data();
    std::vector<Label> out;
    std::map<int, int> glyphsOn;
    const auto point = [&](int id) { return document::FindPoint(drawn, id)->at; };
    const auto shape = [&](int id) { return document::GeometryOf(drawn, *document::FindCurve(drawn, id)); };
    const auto onCurve = [&](int id) {
        const auto samples = kernel::SampleCurve(shape(id), 8);
        return samples.size() == 2 ? Middle(samples[0], samples[1]) : samples[samples.size() / 3];
    };
    const QFontMetricsF metrics(font());
    const auto add = [&](const SketchConstraint& c, QPointF at, const QString& text, bool isDimension) {
        const double wide = std::max(metrics.horizontalAdvance(text) + 6.0, 14.0);
        out.push_back({c.id, QRectF(at.x() - 0.5 * wide, at.y() - 8.0, wide, 16.0), text, isDimension});
    };
    for (const auto& c : drawn.constraints) {
        // As in the parameters, "fx" marks a size that a formula computes.
        const QString number = (c.formula.empty() ? QString() : QStringLiteral("fx: ")) + QString::number(c.value, 'f', 2);
        const auto beside = [&](const Vec2& a, const Vec2& b, double gap) {
            const QPointF from = ToScreen(a);
            const QPointF to = ToScreen(b);
            const double length = std::max(Distance(from, to), 1.0);
            const QPointF side((to.y() - from.y()) / length, -(to.x() - from.x()) / length);
            return 0.5 * (from + to) + gap * side;
        };
        switch (c.kind) {
        case SketchConstraintKind::Distance:
            add(c, beside(point(c.points[0]), point(c.points[1]), kDimensionGap), number, true);
            break;
        case SketchConstraintKind::PointLineDistance: {
            const auto line = shape(c.curves[0]).points;
            const Vec2 from = point(c.points[0]);
            add(c, ToScreen(Middle(from, FootOnLine(line[0], line[1], from))), number, true);
            break;
        }
        case SketchConstraintKind::Angle: {
            const auto a = shape(c.curves[0]).points;
            const auto b = shape(c.curves[1]).points;
            add(c, ToScreen(Middle(Middle(a[0], a[1]), Middle(b[0], b[1]))), number + QChar(0x00B0), true);
            break;
        }
        case SketchConstraintKind::Diameter: {
            const auto round = shape(c.curves[0]);
            add(c, ToScreen(round.points[0]) + QPointF(0.0, -14.0), QChar(0x2300) + number, true);
            break;
        }
        default: {
            const int carrier = c.curves.empty() ? -c.points[0] : c.curves[0];
            const QPointF at = ToScreen(c.curves.empty() || c.kind == SketchConstraintKind::PointOnCurve
                                            ? point(c.points[0])
                                            : onCurve(c.curves[0]));
            add(c, at + QPointF(14.0 + 17.0 * glyphsOn[carrier]++, 13.0), Glyph(c.kind), false);
            break;
        }
        }
    }
    return out;
}

void SketchCanvas::DrawDimensionLines(QPainter& painter) const {
    const auto& drawn = editor_.Data();
    painter.setPen(QPen(CurrentTheme().faintText, 1.0));
    for (const auto& c : drawn.constraints) {
        if (c.kind == SketchConstraintKind::Distance) {
            const QPointF from = ToScreen(document::FindPoint(drawn, c.points[0])->at);
            const QPointF to = ToScreen(document::FindPoint(drawn, c.points[1])->at);
            const double length = std::max(Distance(from, to), 1.0);
            const QPointF side((to.y() - from.y()) / length, -(to.x() - from.x()) / length);
            const QPointF shift = kDimensionGap * side;
            painter.drawLine(from + 3.0 * side, from + shift + 4.0 * side);
            painter.drawLine(to + 3.0 * side, to + shift + 4.0 * side);
            painter.drawLine(from + shift, to + shift);
        } else if (c.kind == SketchConstraintKind::PointLineDistance) {
            const auto line = document::GeometryOf(drawn, *document::FindCurve(drawn, c.curves[0])).points;
            const Vec2 from = document::FindPoint(drawn, c.points[0])->at;
            painter.drawLine(ToScreen(from), ToScreen(FootOnLine(line[0], line[1], from)));
        }
    }
}

void SketchCanvas::DrawPreview(QPainter& painter) const {
    if (tool_ == Tool::Select || tool_ == Tool::Project || tool_ == Tool::Trim || tool_ == Tool::Extend ||
        tool_ == Tool::Split) {
        return;
    }
    if (tool_ == Tool::Fillet || tool_ == Tool::Chamfer) {
        if (const Snap corner = SnapAt(cursor_); corner.point != 0) {
            painter.setPen(QPen(CurrentTheme().accent, 1.5));
            painter.drawEllipse(ToScreen(corner.at), 7.0, 7.0);
        }
        return;
    }
    const Snap end = tool_ == Tool::Line ? Straightened(SnapAt(cursor_)) : SnapAt(cursor_);
    if (end.point != 0 || end.curve != 0) {
        painter.setPen(QPen(QColor(QStringLiteral("#16a34a")), 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(ToScreen(end.at), 6.0, 6.0);
    }
    if (clicks_.empty()) {
        return;
    }
    painter.setPen(QPen(CurrentTheme().accent, 1.2, Qt::DashLine));
    const Vec2 start = clicks_[0].at;
    switch (tool_) {
    case Tool::Line:
        DrawCurve(painter, {SketchCurveKind::Line, {start, end.at}, 0.0});
        break;
    case Tool::Circle:
        DrawCurve(painter, {SketchCurveKind::Circle, {start}, Distance(start, end.at)});
        break;
    case Tool::Rect:
        painter.drawRect(QRectF(ToScreen(start), ToScreen(end.at)).normalized());
        break;
    case Tool::Polygon: {
        const double radius = Distance(start, end.at);
        const double from = std::atan2(end.at.v - start.v, end.at.u - start.u);
        QPolygonF corners;
        for (int i = 0; i < sides_; ++i) {
            const double angle = from + 2.0 * std::numbers::pi * i / sides_;
            corners << ToScreen({start.u + radius * std::cos(angle), start.v + radius * std::sin(angle)});
        }
        painter.drawPolygon(corners);
        break;
    }
    case Tool::ArcThrough:
    case Tool::Slot:
    case Tool::Ellipse: {
        if (clicks_.size() == 1) {
            DrawCurve(painter, {SketchCurveKind::Line, {start, end.at}, 0.0});
            break;
        }
        const Vec2 other = clicks_[1].at;
        const double wide = DistanceToLine(start, other, end.at);
        if (tool_ == Tool::ArcThrough) {
            DrawCurve(painter, ArcThrough(start, end.at, other));
        } else if (tool_ == Tool::Ellipse) {
            DrawCurve(painter, {SketchCurveKind::Ellipse, {start, other}, wide});
        } else {
            // A thick line with round ends has the shape of a slot.
            QPainterPath middle(ToScreen(start));
            middle.lineTo(ToScreen(other));
            QPainterPathStroker outline;
            outline.setWidth(2.0 * wide * scale_);
            outline.setCapStyle(Qt::RoundCap);
            painter.drawPath(outline.createStroke(middle));
        }
        break;
    }
    case Tool::Arc:
        if (clicks_.size() == 1) {
            DrawCurve(painter, {SketchCurveKind::Line, {start, end.at}, 0.0});
        } else {
            const Vec2 from = clicks_[1].at;
            const double turn = (from.u - start.u) * (end.at.v - start.v) - (from.v - start.v) * (end.at.u - start.u);
            const double radius = Distance(start, from);
            const double angle = std::atan2(end.at.v - start.v, end.at.u - start.u);
            const Vec2 to{start.u + radius * std::cos(angle), start.v + radius * std::sin(angle)};
            DrawCurve(painter, {SketchCurveKind::Arc,
                                turn >= 0.0 ? std::vector<Vec2>{start, from, to} : std::vector<Vec2>{start, to, from},
                                0.0});
        }
        break;
    case Tool::Spline: {
        std::vector<Vec2> through;
        for (const auto& click : clicks_) {
            through.push_back(click.at);
        }
        through.push_back(end.at);
        DrawCurve(painter, {SketchCurveKind::Spline, through, 0.0});
        break;
    }
    default:
        break;
    }
}

void SketchCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    Paint(painter);
}

void SketchCanvas::PaintCopy(QPainter& painter, const QSize& wanted) {
    if (size() != wanted) {
        resize(wanted);
        if (!fitted_) {
            FitAll(); // A hidden widget hears of its new size only when it is shown.
        }
    }
    painter.setFont(font());
    Paint(painter);
}

void SketchCanvas::Paint(QPainter& painter) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    const Theme& theme = CurrentTheme();
    painter.fillRect(rect(), theme.canvasBottom.lighter(theme.dark ? 60 : 102));

    painter.setPen(QPen(theme.dark ? QColor(0x9b, 0x4a, 0x4a) : QColor(0xfc, 0xa5, 0xa5), 1.0));
    const QPointF origin = ToScreen({});
    painter.drawLine(QPointF(0.0, origin.y()), QPointF(width(), origin.y()));
    painter.setPen(QPen(theme.dark ? QColor(0x3f, 0x8a, 0x55) : QColor(0x86, 0xef, 0xac), 1.0));
    painter.drawLine(QPointF(origin.x(), 0.0), QPointF(origin.x(), height()));

    painter.setPen(QPen(tool_ == Tool::Project ? theme.faintText : theme.border, 1.2));
    for (const auto& edge : model_) {
        DrawCurve(painter, ShapeOf(edge));
    }

    const auto& drawn = editor_.Data();
    const bool complete = editor_.Status().dofStatus == sketch::DofStatus::FullyConstrained;
    const QColor selected(QStringLiteral("#ea580c"));
    const QColor projected = theme.dark ? QColor(0xe0, 0xb0, 0x50) : QColor(0xa1, 0x62, 0x07);
    const QColor ink = complete ? theme.text : theme.accent;
    painter.setBrush(Qt::NoBrush);
    for (const auto& curve : drawn.curves) {
        const bool isSelected = Contains(selection_.curves, curve.id);
        painter.setPen(QPen(isSelected ? selected : curve.fixed ? projected : ink, isSelected ? 3.0 : 2.0,
                            curve.construction ? Qt::DashLine : Qt::SolidLine));
        DrawCurve(painter, document::GeometryOf(drawn, curve));
    }
    for (const auto& text : drawn.texts) {
        const QColor color = Contains(selection_.points, text.anchor) ? selected : ink;
        painter.setPen(QPen(color, 1.0));
        painter.setBrush(QColor(color.red(), color.green(), color.blue(), 60));
        painter.drawPath(PathOf(text));
    }
    painter.setPen(QPen(ink, 1.5));
    for (const auto& at : document::LoosePointsOf(drawn)) {
        const QPointF center = ToScreen(at); // A cross, so that it stands out from the ends of lines
        painter.drawLine(center - QPointF(6.0, 0.0), center + QPointF(6.0, 0.0));
        painter.drawLine(center - QPointF(0.0, 6.0), center + QPointF(0.0, 6.0));
    }
    painter.setPen(Qt::NoPen);
    for (const auto& point : drawn.points) {
        const bool isSelected = Contains(selection_.points, point.id);
        painter.setBrush(isSelected ? selected : point.fixed ? projected : ink);
        painter.drawEllipse(ToScreen(point.at), isSelected ? 5.0 : 3.0, isSelected ? 5.0 : 3.0);
    }

    painter.setBrush(Qt::NoBrush);
    DrawDimensionLines(painter);
    for (const auto& label : Labels()) {
        const bool isSelected = Contains(selection_.constraints, label.constraint);
        painter.setPen(isSelected ? selected : theme.faintText);
        painter.setBrush(label.isDimension ? theme.field : theme.surface);
        painter.drawRoundedRect(label.box, 3.0, 3.0);
        painter.setPen(isSelected ? selected : theme.text);
        painter.drawText(label.box, Qt::AlignCenter, label.text);
    }

    painter.setBrush(Qt::NoBrush);
    DrawPreview(painter);
    if (boxFrom_ && dragging_) {
        painter.setPen(QPen(CurrentTheme().accent, 1.0, Qt::DashLine));
        painter.drawRect(QRectF(*boxFrom_, cursor_).normalized());
    }
}

} // namespace spark3d::ui::desktop
