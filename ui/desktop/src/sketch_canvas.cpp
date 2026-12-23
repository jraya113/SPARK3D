#include "sketch_canvas.hpp"

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <array>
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
using kernel::Vec3;
using sketch::EditError;

constexpr double kPointReach = 9.0; // Pixels
constexpr double kCurveReach = 7.0;
constexpr double kDragStart = 4.0;
constexpr double kStraightDegrees = 3.0;
constexpr double kDimensionGap = 26.0;
constexpr double kFill = 0.75;       // Of the view, by what is in it after a fit
constexpr double kEmptyHalf = 45.0;  // Millimetres to each side of the origin in an empty document
constexpr double kNearest = 0.5;     // Depth in millimetres. Closer points count as behind the camera.
constexpr double kFarAway = 1.0e6;   // Pixels

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// The direction of the sketch's second axis.
Vec3 UpOf(const kernel::Plane3& plane) {
    const Vec3& n = plane.normal;
    const Vec3& x = plane.xDir;
    return {n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
}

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
    camera_.parallelProjection = true;
}

void SketchCanvas::Open(document::SketchData sketch, const kernel::Plane3& plane,
                        std::vector<sketch::ProjectedEdge2D> model, std::vector<Vec3> around) {
    editor_ = sketch::SketchEditor(std::move(sketch));
    plane_ = plane;
    model_ = std::move(model);
    around_ = std::move(around);
    lensSize_ = {};
    selection_ = {};
    clicks_.clear();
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

void SketchCanvas::SetView(viewport::ViewportWidget* view) {
    if (view_ == view) {
        return;
    }
    if (view_) {
        disconnect(view_, nullptr, this, nullptr);
    }
    view_ = view;
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    if (!view_) {
        return;
    }
    connect(view_, &viewport::ViewportWidget::CameraChanged, this, &SketchCanvas::SetCamera);
    connect(view_, &viewport::ViewportWidget::NavigationToolChanged, this, [this](viewport::NavigationTool tool) {
        // The left button moves the view now, so let it through.
        const bool moves = tool != viewport::NavigationTool::None;
        setAttribute(Qt::WA_TransparentForMouseEvents, moves);
        if (!moves && isVisible()) {
            setFocus();
        }
    });
    SetCamera(view_->CaptureCameraState());
}

void SketchCanvas::SetCamera(const viewport::CameraState& camera) {
    camera_ = camera;
    lensSize_ = {};
    update();
}

void SketchCanvas::MoveCamera(const viewport::CameraState& camera, bool animate) {
    if (view_) {
        view_->TurnTo(camera, animate); // Reports back through CameraChanged
    } else {
        SetCamera(camera);
    }
}

Vec3 SketchCanvas::InModel(const Vec2& at) const {
    const Vec3& x = plane_.xDir;
    const Vec3 y = UpOf(plane_);
    return {plane_.origin.x + at.u * x.x + at.v * y.x, plane_.origin.y + at.u * x.y + at.v * y.y,
            plane_.origin.z + at.u * x.z + at.v * y.z};
}

const QTransform& SketchCanvas::Lens() const {
    if (lensSize_ == size() && !lensSize_.isEmpty()) {
        return lens_;
    }
    lensSize_ = size();
    const auto axes = viewport::AxesOf(camera_);
    const Vec3 eye{camera_.position[0], camera_.position[1], camera_.position[2]};
    const double half = camera_.parallelProjection ? camera_.parallelScale
                                                   : std::tan(camera_.viewAngle * std::numbers::pi / 360.0);
    const double zoom = 0.5 * height() / half;
    // What one step to the right, one step up and the origin of the sketch add to each coordinate
    const auto row = [&](const Vec3& step, double constant) {
        const double depth = camera_.parallelProjection ? constant : Dot(step, axes.forward);
        return std::array<double, 3>{0.5 * width() * depth + zoom * Dot(step, axes.right),
                                     0.5 * height() * depth - zoom * Dot(step, axes.up), depth};
    };
    const auto u = row(plane_.xDir, 0.0);
    const auto v = row(UpOf(plane_), 0.0);
    const auto o = row({plane_.origin.x - eye.x, plane_.origin.y - eye.y, plane_.origin.z - eye.z}, 1.0);
    lens_ = QTransform(u[0], u[1], u[2], v[0], v[1], v[2], o[0], o[1], o[2]);
    return lens_;
}

QPointF SketchCanvas::ToScreen(const Vec2& at) const {
    const QTransform& lens = Lens();
    const double depth = lens.m13() * at.u + lens.m23() * at.v + lens.m33();
    if (depth < kNearest) {
        return {-kFarAway, -kFarAway}; // Behind the camera
    }
    return {(lens.m11() * at.u + lens.m21() * at.v + lens.m31()) / depth,
            (lens.m12() * at.u + lens.m22() * at.v + lens.m32()) / depth};
}

std::optional<Vec2> SketchCanvas::ToSketch(const QPointF& at) const {
    const auto point = viewport::PointOnPlane(camera_, width(), height(), {at.x(), at.y()}, plane_);
    if (!point) {
        return std::nullopt;
    }
    const Vec3 offset{point->x - plane_.origin.x, point->y - plane_.origin.y, point->z - plane_.origin.z};
    return Vec2{Dot(offset, plane_.xDir), Dot(offset, UpOf(plane_))};
}

double SketchCanvas::Pixels(const Vec2& a, const Vec2& b) const {
    return Distance(ToScreen(a), ToScreen(b));
}

double SketchCanvas::PixelsTo(const std::vector<Vec2>& samples, const QPointF& at) const {
    std::vector<Vec2> shown;
    shown.reserve(samples.size());
    for (const auto& sample : samples) {
        const QPointF p = ToScreen(sample);
        shown.push_back({p.x(), p.y()});
    }
    const Vec2 place{at.x(), at.y()};
    return shown.empty() ? kFarAway : Distance(NearestOn(shown, place), place);
}

QPainterPath SketchCanvas::PathThrough(const std::vector<Vec2>& points) const {
    const QTransform& lens = Lens();
    const auto depth = [&](const Vec2& p) { return lens.m13() * p.u + lens.m23() * p.v + lens.m33(); };
    QPainterPath path;
    bool drawing = false;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const double here = depth(points[i]);
        const bool visible = here >= kNearest;
        if (i > 0 && visible != drawing) {
            // The line passes the camera. Draw the part in front of it.
            const double before = depth(points[i - 1]);
            const double t = (kNearest * 1.01 - before) / (here - before);
            const Vec2 edge{points[i - 1].u + t * (points[i].u - points[i - 1].u),
                            points[i - 1].v + t * (points[i].v - points[i - 1].v)};
            visible ? path.moveTo(ToScreen(edge)) : path.lineTo(ToScreen(edge));
        }
        if (visible) {
            i == 0 ? path.moveTo(ToScreen(points[i])) : path.lineTo(ToScreen(points[i]));
        }
        drawing = visible;
    }
    return path;
}

viewport::CameraState SketchCanvas::Fitted(const viewport::CameraState& camera) const {
    std::vector<Vec3> points = around_;
    const auto include = [&](const ProfileCurve& curve) {
        for (const auto& p : kernel::SampleCurve(curve, 24)) {
            points.push_back(InModel(p));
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
        points.push_back(InModel(point));
    }
    if (points.empty()) {
        for (const double side : {-kEmptyHalf, kEmptyHalf}) {
            points.push_back(InModel({side, side}));
        }
    }
    const QSize room = view_ ? view_->size() : size();
    return viewport::FittingCamera(camera, points, static_cast<double>(room.width()) / std::max(room.height(), 1), kFill);
}

void SketchCanvas::FitAll() {
    MoveCamera(Fitted(camera_), false);
}

void SketchCanvas::FaceSketch(bool animate) {
    const auto facing = viewport::FacingCamera(camera_, plane_.origin, plane_.normal, UpOf(plane_));
    MoveCamera(Fitted(projector_ ? projector_(facing) : facing), animate);
}

bool SketchCanvas::FacesSketch() const {
    constexpr double kSquare = 0.99999; // About a quarter of a degree
    return Dot(viewport::DirectionToCamera(camera_), plane_.normal) > kSquare;
}

void SketchCanvas::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!view_ && !fitted_) {
        FitAll();
    }
}

void SketchCanvas::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!view_ && !fitted_) {
        FitAll();
    }
}

void SketchCanvas::PassToView(QEvent* event) {
    QCoreApplication::sendEvent(view_, event);
    setFocus(); // The 3D view takes the focus with a click.
}

void SketchCanvas::wheelEvent(QWheelEvent* event) {
    if (view_) {
        PassToView(event);
    } else {
        ZoomAt(event->position(), std::pow(1.0015, event->angleDelta().y()));
    }
    event->accept();
}

void SketchCanvas::ZoomAt(const QPointF& at, double factor) {
    fitted_ = true;
    if (view_) {
        view_->ZoomAt(at.x(), at.y(), factor);
        return;
    }
    // The point under `at` stays in place.
    const QPointF aside = at - QPointF(0.5 * width(), 0.5 * height());
    auto camera = camera_;
    camera.parallelScale = std::clamp(camera.parallelScale / factor, 1.0e-2, 1.0e6);
    SetCamera(camera);
    PanBy(aside * (1.0 - factor));
}

void SketchCanvas::PanBy(const QPointF& distance) {
    fitted_ = true;
    if (view_) {
        view_->PanByPixels(distance.x(), distance.y());
        return;
    }
    const auto axes = viewport::AxesOf(camera_);
    const double scale = 2.0 * camera_.parallelScale / std::max(height(), 1);
    const Vec3 shift{-scale * (distance.x() * axes.right.x - distance.y() * axes.up.x),
                     -scale * (distance.x() * axes.right.y - distance.y() * axes.up.y),
                     -scale * (distance.x() * axes.right.z - distance.y() * axes.up.z)};
    auto camera = camera_;
    camera.position = {camera.position[0] + shift.x, camera.position[1] + shift.y, camera.position[2] + shift.z};
    camera.focalPoint = {camera.focalPoint[0] + shift.x, camera.focalPoint[1] + shift.y, camera.focalPoint[2] + shift.z};
    SetCamera(camera);
}

// --- Picking ---

int SketchCanvas::CurveAt(const QPointF& screen) const {
    int nearest = 0;
    double reach = reach_ * kCurveReach;
    for (const auto& curve : editor_.Data().curves) {
        const auto samples = kernel::SampleCurve(document::GeometryOf(editor_.Data(), curve), 96);
        const double distance = PixelsTo(samples, screen);
        if (distance < reach) {
            reach = distance;
            nearest = curve.id;
        }
    }
    return nearest;
}

SketchCanvas::Snap SketchCanvas::SnapAt(const QPointF& screen) const {
    Snap snap;
    snap.at = ToSketch(screen).value_or(Vec2{});
    double reach = reach_ * kPointReach;
    for (const auto& point : editor_.Data().points) {
        const double distance = Distance(ToScreen(point.at), screen);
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
    if (Pixels(start.at, end.at) < 2.0) {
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
    const Vec2 beside{end.at.u, start.at.v};
    if (Pixels(start.at, beside) < 2.0 || Pixels(beside, end.at) < 2.0) {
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
                                Pixels(clicks[i].at, clicks[0].at) < kPointReach;
            through.push_back(closes ? through.front() : Place(clicks[i]));
        }
        editor_.AddSpline(through, construction_);
        return {};
    }));
}

void SketchCanvas::ProjectAt(const QPointF& screen) {
    const sketch::ProjectedEdge2D* nearest = nullptr;
    double reach = reach_ * kPointReach;
    for (const auto& edge : model_) {
        const auto samples = kernel::SampleCurve(ShapeOf(edge), 96);
        if (samples.empty()) {
            continue;
        }
        const double distance = PixelsTo(samples, screen);
        if (distance < reach) {
            reach = distance;
            nearest = &edge;
        }
    }
    if (!nearest) {
        emit Message(tr("There is no edge of the model here."));
    } else if (Done(editor_.Project(*nearest))) {
        emit Message(nearest->edgeId.empty() ? tr("Copied an edge of another part. It does not follow that part.")
                                             : tr("Projected edge %1.").arg(QString::fromStdString(nearest->edgeId)));
    }
}

void SketchCanvas::Click(const QPointF& screen) {
    if (tool_ != Tool::Select && !ToSketch(screen)) {
        emit Message(tr("The sketch is seen from the side here. Turn the view to it first, for example with Look At."));
        return;
    }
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
        } else if (const double radius = Distance(clicks_[0].at, snap.at); Pixels(clicks_[0].at, snap.at) >= 2.0) {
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
            if (clicks_.empty() || Pixels(clicks_[0].at, snap.at) >= 2.0) {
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
        } else if (Pixels(clicks_[0].at, snap.at) >= 2.0) {
            const Vec2 center = clicks_[0].at;
            clicks_.push_back(snap);
            DrawnShape([&]() { return editor_.AddPolygon(center, snap.at, sides_); });
        }
        break;
    case Tool::ArcThrough:
    case Tool::Slot:
    case Tool::Ellipse: {
        if (clicks_.size() < 2) {
            if (clicks_.empty() || Pixels(clicks_[0].at, snap.at) >= 2.0) {
                clicks_.push_back(snap);
            }
            break;
        }
        const Vec2 a = clicks_[0].at;
        const Vec2 b = clicks_[1].at;
        const double wide = DistanceToLine(a, b, snap.at);
        if (Pixels(FootOnLine(a, b, snap.at), snap.at) < 2.0) {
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
        if (view_) {
            viewDrag_ = true;
            PassToView(event);
        } else {
            panFrom_ = event->position();
        }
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
    draggedPoint_ = SnapAt(at).point;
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
        Move(event->position(), event->buttons() & Qt::LeftButton);
    }
}

void SketchCanvas::Move(const QPointF& at, bool pressed) {
    cursor_ = at;
    if (pressed && tool_ == Tool::Select && (dragging_ || Distance(cursor_, pressed_) > kDragStart)) {
        dragging_ = true;
        const auto to = ToSketch(cursor_);
        if (draggedPoint_ != 0 && to) {
            const auto error = editor_.MovePoint(draggedPoint_, *to);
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
    } else if (event->button() == Qt::MiddleButton) {
        FitAll();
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
    if (view_) {
        view_->FinishTurn();
    }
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
    painter.drawPath(PathThrough(samples));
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
        const QString number = (c.formula.empty() ? QString() : QStringLiteral("fx: ")) +
                               (unit_ == document::LengthUnit::Millimeter || c.kind == SketchConstraintKind::Angle
                                    ? QString::number(c.value, 'f', 2)
                                    : viewport::NumberText(c.value / document::MillimetersIn(unit_), document::DecimalsFor(c.value, unit_)));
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

double SketchCanvas::AxisReach() const {
    const auto length = [](const std::array<double, 3>& a, const Vec3& b) {
        return std::hypot(a[0] - b.x, a[1] - b.y, a[2] - b.z);
    };
    return 10.0 * (length(camera_.position, plane_.origin) + length(camera_.focalPoint, plane_.origin) +
                   camera_.parallelScale);
}

void SketchCanvas::DrawPreview(QPainter& painter) const {
    if (!ToSketch(cursor_) || tool_ == Tool::Select || tool_ == Tool::Project || tool_ == Tool::Trim || tool_ == Tool::Extend ||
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
        painter.drawPath(PathThrough({start, {end.at.u, start.v}, end.at, {start.u, end.at.v}, start}));
        break;
    case Tool::Polygon: {
        const double radius = Distance(start, end.at);
        const double from = std::atan2(end.at.v - start.v, end.at.u - start.u);
        std::vector<Vec2> corners;
        for (int i = 0; i <= sides_; ++i) {
            const double angle = from + 2.0 * std::numbers::pi * i / sides_;
            corners.push_back({start.u + radius * std::cos(angle), start.v + radius * std::sin(angle)});
        }
        painter.drawPath(PathThrough(corners));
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
            sketch::SketchEditor slot;
            if (slot.AddSlot(start, other, wide).empty()) {
                for (const auto& curve : slot.Data().curves) {
                    if (!curve.construction) {
                        DrawCurve(painter, document::GeometryOf(slot.Data(), curve));
                    }
                }
            }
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
        if (!view_ && !fitted_) {
            FitAll(); // A hidden widget hears of its new size only when it is shown.
        }
    }
    painter.setFont(font());
    Paint(painter);
}

void SketchCanvas::Paint(QPainter& painter) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    const Theme& theme = CurrentTheme();
    if (!view_) {
        painter.fillRect(rect(), theme.canvasBottom.lighter(theme.dark ? 60 : 102));
    }

    painter.setPen(QPen(theme.dark ? QColor(0x9b, 0x4a, 0x4a) : QColor(0xfc, 0xa5, 0xa5), 1.0));
    const double reach = AxisReach();
    painter.drawPath(PathThrough({{-reach, 0.0}, {reach, 0.0}}));
    painter.setPen(QPen(theme.dark ? QColor(0x3f, 0x8a, 0x55) : QColor(0x86, 0xef, 0xac), 1.0));
    painter.drawPath(PathThrough({{0.0, -reach}, {0.0, reach}}));

    if (tool_ == Tool::Project || !view_) {
        painter.setPen(QPen(tool_ == Tool::Project ? theme.faintText : theme.border, 1.2));
        for (const auto& edge : model_) {
            DrawCurve(painter, ShapeOf(edge));
        }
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
