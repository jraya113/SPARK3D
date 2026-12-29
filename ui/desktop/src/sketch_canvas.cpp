#include "sketch_canvas.hpp"

#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPaintDevice>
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
constexpr double kFingerReach = 14.0; // Around the text of a dimension
constexpr double kDragStart = 4.0;
constexpr double kStraightDegrees = 3.0;
constexpr double kFill = 0.75;       // Of the view, by what is in it after a fit
constexpr double kEmptyHalf = 45.0;  // Millimetres to each side of the origin in an empty document
constexpr double kSign = 18.0; // Pixels: a constraint in the sketch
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

ProfileCurve CurveOf(const sketch::ProjectedEdge2D& edge) {
    switch (edge.kind) {
    case sketch::ProjectedCurveKind::Line: return {SketchCurveKind::Line, {edge.start, edge.end}, 0.0};
    case sketch::ProjectedCurveKind::Arc: return {SketchCurveKind::Arc, {edge.center, edge.start, edge.end}, 0.0};
    case sketch::ProjectedCurveKind::Circle: return {SketchCurveKind::Circle, {edge.center}, edge.radius};
    case sketch::ProjectedCurveKind::Polyline: return {SketchCurveKind::Spline, edge.points, 0.0};
    case sketch::ProjectedCurveKind::Point: break;
    }
    return {SketchCurveKind::Line, {}, 0.0};
}

/// The button in the ribbon that makes such a constraint has the same picture.
QString IconOf(SketchConstraintKind kind) {
    switch (kind) {
    case SketchConstraintKind::Horizontal: return QStringLiteral("horizontal");
    case SketchConstraintKind::Vertical: return QStringLiteral("vertical");
    case SketchConstraintKind::Parallel: return QStringLiteral("parallel");
    case SketchConstraintKind::Perpendicular: return QStringLiteral("perpendicular");
    case SketchConstraintKind::Tangent: return QStringLiteral("tangent");
    case SketchConstraintKind::Concentric: return QStringLiteral("concentric");
    case SketchConstraintKind::Equal: return QStringLiteral("equal");
    case SketchConstraintKind::Symmetric: return QStringLiteral("symmetric");
    case SketchConstraintKind::Midpoint: return QStringLiteral("sketch-midpoint");
    case SketchConstraintKind::Fixed: return QStringLiteral("fix-point");
    case SketchConstraintKind::Coincident:
    case SketchConstraintKind::PointOnCurve: return QStringLiteral("coincident");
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
                        std::vector<sketch::ProjectedEdge2D> model, std::vector<Vec3> around, bool fromBehind) {
    const bool keepsRelations = editor_.KeepsRelations(); // A setting, not a part of the sketch
    editor_ = sketch::SketchEditor(std::move(sketch));
    editor_.SetKeepRelations(keepsRelations);
    plane_ = plane;
    fromBehind_ = fromBehind;
    model_ = std::move(model);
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
    case Tool::Project: emit Message(tr("Click a face to project all of its edges, or click a single edge.")); break;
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

viewport::CameraState SketchCanvas::BackTo(const viewport::CameraState& before) const {
    const QSize room = view_ ? view_->size() : size();
    const auto shows = [&](const Vec2& place) {
        const auto at = viewport::ProjectToScreen(before, room.width(), room.height(), InModel(place));
        return at && at->x >= 0.0 && at->y >= 0.0 && at->x <= room.width() && at->y <= room.height();
    };
    const auto& drawn = editor_.Data();
    const bool isInSight = std::all_of(drawn.curves.begin(), drawn.curves.end(), [&](const auto& curve) {
        const auto samples = kernel::SampleCurve(document::GeometryOf(drawn, curve), 24);
        return sketch::SketchEditor::IsAxisLine(curve) || std::all_of(samples.begin(), samples.end(), shows);
    });
    return isInSight ? before : Fitted(before);
}

void SketchCanvas::FitAll() {
    MoveCamera(Fitted(camera_), false);
}

void SketchCanvas::FaceSketch(bool animate) {
    const auto facing = viewport::FacingCamera(camera_, plane_.origin, Front(), UpOf(plane_));
    MoveCamera(Fitted(projector_ ? projector_(facing) : facing), animate);
}

bool SketchCanvas::FacesSketch(const viewport::CameraState& camera) const {
    constexpr double kSquare = 0.99999; // About a quarter of a degree
    return Dot(viewport::DirectionToCamera(camera), Front()) > kSquare;
}

Vec3 SketchCanvas::Front() const {
    const Vec3& n = plane_.normal;
    return fromBehind_ ? Vec3{-n.x, -n.y, -n.z} : n;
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

std::vector<Vec2> SketchCanvas::WholeAxis(const document::SketchCurve& axis) const {
    const Vec2 way = document::GeometryOf(editor_.Data(), axis).points[1];
    const double reach = AxisReach();
    return {{-reach * way.u, -reach * way.v}, {reach * way.u, reach * way.v}};
}

bool SketchCanvas::IsAxisEnd(int point) const {
    const auto& curves = editor_.Data().curves;
    return std::any_of(curves.begin(), curves.end(), [&](const auto& curve) {
        return sketch::SketchEditor::IsAxisLine(curve) && curve.points[1] == point;
    });
}

int SketchCanvas::CurveAt(const QPointF& screen) const {
    int nearest = 0;
    double reach = reach_ * kCurveReach;
    for (const auto& curve : editor_.Data().curves) {
        const auto samples = sketch::SketchEditor::IsAxisLine(curve)
                                 ? WholeAxis(curve)
                                 : kernel::SampleCurve(document::GeometryOf(editor_.Data(), curve), 96);
        const double distance = PixelsTo(samples, screen);
        // An axis runs through much, so anything else at the same place comes first.
        if (distance + (sketch::SketchEditor::IsAxisLine(curve) ? 1.0 : 0.0) < reach) {
            reach = distance;
            nearest = curve.id;
        }
    }
    return nearest;
}

SketchCanvas::Snap SketchCanvas::PickAt(const QPointF& screen) const {
    Snap snap;
    snap.at = ToSketch(screen).value_or(Vec2{});
    double reach = reach_ * kPointReach;
    const auto hidden = document::HiddenPointsOf(editor_.Data());
    for (const auto& point : editor_.Data().points) {
        const double distance = Distance(ToScreen(point.at), screen);
        if (distance < reach && !IsAxisEnd(point.id) && !Contains(hidden, point.id)) {
            reach = distance;
            snap = {point.at, point.id};
        }
    }
    if (snap.point != 0) {
        return snap;
    }
    if (Distance(ToScreen({}), screen) < reach_ * kPointReach) {
        snap.at = {};
        snap.origin = true;
        return snap;
    }
    if (const int id = CurveAt(screen); id != 0) {
        const auto& curve = *document::FindCurve(editor_.Data(), id);
        const auto shape = document::GeometryOf(editor_.Data(), curve);
        snap.curve = id;
        if (sketch::SketchEditor::IsAxisLine(curve)) {
            snap.at = FootOnLine(shape.points[0], shape.points[1], snap.at);
            return snap;
        }
        if (shape.kind == SketchCurveKind::Line) {
            const Vec2 middle = Middle(shape.points[0], shape.points[1]);
            if (Distance(ToScreen(middle), screen) < reach_ * kPointReach) {
                snap.at = middle;
                snap.middle = true;
                return snap;
            }
        }
        if (shape.kind == SketchCurveKind::Circle || shape.kind == SketchCurveKind::Arc) {
            const double radius = shape.kind == SketchCurveKind::Circle
                                      ? shape.radius
                                      : Distance(shape.points[0], shape.points[1]);
            const double angle = std::atan2(snap.at.v - shape.points[0].v, snap.at.u - shape.points[0].u);
            snap.at = {shape.points[0].u + radius * std::cos(angle), shape.points[0].v + radius * std::sin(angle)};
        } else {
            snap.at = NearestOn(kernel::SampleCurve(shape, 400), snap.at);
        }
    }
    return snap;
}

SketchCanvas::Snap SketchCanvas::Straightened(const Snap& end) const {
    Snap out = end;
    if (clicks_.empty() || end.point != 0 || end.curve != 0 || end.origin || end.edge) {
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

std::vector<Vec2> SketchCanvas::SamplesOf(const sketch::ProjectedEdge2D& edge) const {
    return kernel::SampleCurve(CurveOf(edge), 96);
}

void SketchCanvas::DrawEdge(QPainter& painter, const sketch::ProjectedEdge2D& edge) const {
    DrawCurve(painter, CurveOf(edge));
}

void SketchCanvas::ProjectAt(const QPointF& screen) {
    const auto edges = EdgesAt(screen);
    if (edges.empty()) {
        const Axis axis = AxisAt(screen);
        if (axis == Axis::None) {
            emit Message(tr("There is no face or edge of the model here."));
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
    emit Message(edges.size() > 1       ? tr("Projected %1 edges of the face.").arg(done)
                 : edge.edgeId.empty() ? tr("Copied an edge of another part. It does not follow that part.")
                                       : tr("Projected edge %1.").arg(QString::fromStdString(edge.edgeId)));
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

void SketchCanvas::ClickSelect(const QPointF& screen) {
    for (const auto& label : Labels()) {
        if (label.box.contains(screen)) {
            Toggle(selection_.constraints, label.constraint);
            update();
            return;
        }
    }
    const Snap snap = PickAt(screen);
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
    snapsPaused_ = event->modifiers() & Qt::ControlModifier;
    if (event->button() == Qt::LeftButton && TakeSizeName(event->position())) {
        return;
    }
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

// --- Painting ---

void SketchCanvas::DrawCurve(QPainter& painter, const ProfileCurve& curve) const {
    const auto samples = kernel::SampleCurve(curve, 72);
    painter.drawPath(PathThrough(samples));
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
    const auto addSize = [&](const SketchConstraint& c, const QPointF& at) {
        // While a size is typed, the others show the names that its formula can use.
        const QString text = WantsName() ? QString::fromStdString(document::SizeName(c)) + QStringLiteral(" = ") + SizeText(c) : SizeText(c);
        const double wide = std::max(metrics.horizontalAdvance(text) + 6.0, 14.0);
        out.push_back({c.id, QRectF(at.x() - 0.5 * wide, at.y() - 8.0, wide, 16.0), text, true});
    };
    for (const auto& c : drawn.constraints) {
        if (document::IsDimension(c.kind)) {
            addSize(c, LayOut(c).label);
            continue;
        }
        if (!constraintsShown_) {
            continue;
        }
        const int carrier = c.curves.empty() ? -c.points[0] : c.curves[0];
        const QPointF at = ToScreen(c.curves.empty() || c.kind == SketchConstraintKind::PointOnCurve ||
                                        c.kind == SketchConstraintKind::Midpoint
                                        ? point(c.points[0])
                                        : onCurve(c.curves[0]));
        const QPointF center = at + QPointF(16.0 + (kSign + 2.0) * glyphsOn[carrier]++, 15.0);
        out.push_back({c.id, QRectF(center.x() - 0.5 * kSign, center.y() - 0.5 * kSign, kSign, kSign), {}, false, IconOf(c.kind)});
    }
    return out;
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
        if (const Snap corner = PickAt(cursor_); corner.point != 0) {
            painter.setPen(QPen(CurrentTheme().accent, 1.5));
            painter.drawEllipse(ToScreen(corner.at), 7.0, 7.0);
        }
        return;
    }
    const bool isShape = CurrentShape().has_value();
    const bool draws = isShape || IsSplineTool() || tool_ == Tool::Point || tool_ == Tool::Text;
    const Snap end = isShape ? Aim(cursor_) : draws ? SnapAt(cursor_) : PickAt(cursor_);
    DrawSnap(painter, end, draws);
    if (isShape) {
        DrawShapePreview(painter, end);
        DrawSizes(painter, end.at);
    } else if (IsSplineTool() && !clicks_.empty()) {
        painter.setPen(QPen(CurrentTheme().accent, 1.2, Qt::DashLine));
        std::vector<Vec2> through;
        for (const auto& click : clicks_) {
            through.push_back(click.at);
        }
        through.push_back(end.at);
        DrawCurve(painter, {tool_ == Tool::ControlSpline ? SketchCurveKind::ControlSpline : SketchCurveKind::Spline, through, 0.0});
        if (tool_ == Tool::ControlSpline) {
            painter.setPen(QPen(CurrentTheme().faintText, 1.0, Qt::DotLine));
            painter.drawPath(PathThrough(through));
        }
    }
}

void SketchCanvas::paintEvent(QPaintEvent*) {
    PlaceSizeBox(); // The view may have moved.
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

const QImage& SketchCanvas::SignOf(const QString& icon, double ratio) {
    const auto theme = CurrentTheme().dark ? icons::IconTheme::DesktopDark : icons::IconTheme::DesktopLight;
    const int pixels = static_cast<int>(std::ceil((kSign - 2.0) * ratio));
    const QString key = QStringLiteral("%1/%2/%3").arg(icon).arg(static_cast<int>(theme)).arg(pixels);
    auto& picture = signs_[key];
    if (picture.isNull()) {
        picture = icons::RenderIcon(icon, theme, pixels);
    }
    return picture;
}

void SketchCanvas::DrawImages(QPainter& painter) {
    const auto& drawn = editor_.Data();
    std::erase_if(images_, [&](const auto& known) {
        return std::none_of(drawn.images.begin(), drawn.images.end(), [&](const auto& i) { return i.id == known.first; });
    });
    for (const auto& image : drawn.images) {
        auto& [bytes, picture] = images_[image.id];
        if (bytes != image.data) {
            bytes = image.data;
            picture = QImage::fromData(QByteArrayView(bytes->data(), static_cast<qsizetype>(bytes->size())));
        }
        const auto* line = document::FindCurve(drawn, image.line);
        if (!line || picture.isNull()) {
            continue;
        }
        const auto ends = document::GeometryOf(drawn, *line).points;
        const Vec2 side{ends[1].u - ends[0].u, ends[1].v - ends[0].v};
        const Vec2 up{-side.v * image.aspect, side.u * image.aspect};
        const QTransform& lens = Lens();
        const auto isBehind = [&](const Vec2& at) { return lens.m13() * at.u + lens.m23() * at.v + lens.m33() < kNearest; };
        if (isBehind(ends[0]) || isBehind(ends[1]) || isBehind({ends[0].u + up.u, ends[0].v + up.v}) ||
            isBehind({ends[1].u + up.u, ends[1].v + up.v})) {
            continue;
        }
        // The first row of the picture is its upper edge.
        const double w = picture.width();
        const double h = picture.height();
        const QTransform place(side.u / w, side.v / w, -up.u / h, -up.v / h, ends[0].u + up.u, ends[0].v + up.v);
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.setOpacity(image.opacity);
        painter.setTransform(place * lens, true);
        painter.drawImage(QPointF(0.0, 0.0), picture);
        painter.restore();
    }
}

void SketchCanvas::Paint(QPainter& painter) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    const Theme& theme = CurrentTheme();
    if (!view_) {
        painter.fillRect(rect(), theme.canvasBottom.lighter(theme.dark ? 60 : 102));
    }

    DrawImages(painter);

    painter.setPen(QPen(theme.dark ? QColor(0xc8, 0x55, 0x55) : QColor(0xd9, 0x4a, 0x4a), 1.2));
    const double reach = AxisReach();
    painter.drawPath(PathThrough({{-reach, 0.0}, {reach, 0.0}}));
    painter.setPen(QPen(theme.dark ? QColor(0x46, 0xa8, 0x62) : QColor(0x2e, 0x9e, 0x4f), 1.2));
    painter.drawPath(PathThrough({{0.0, -reach}, {0.0, reach}}));

    if (tool_ == Tool::Project || !view_) {
        painter.setPen(QPen(tool_ == Tool::Project ? theme.faintText : theme.border, 1.2));
        for (const auto& edge : model_) {
            DrawEdge(painter, edge);
        }
    }
    DrawHover(painter);

    const auto& drawn = editor_.Data();
    // Each curve tells for itself whether it can still move.
    const auto& freedom = editor_.Freedom();
    const QColor selected(QStringLiteral("#ea580c"));
    const QColor projected = theme.dark ? QColor(0xe0, 0xb0, 0x50) : QColor(0xa1, 0x62, 0x07);
    const QColor loose = theme.dark ? QColor(0x4d, 0xa6, 0xff) : QColor(0x1a, 0x6f, 0xe8);
    const QColor held = theme.dark ? QColor(0xff, 0xff, 0xff) : QColor(0x10, 0x14, 0x1a);
    const auto inkOf = [&](const std::set<int>& isFree, int id) { return isFree.contains(id) ? loose : held; };
    painter.setBrush(Qt::NoBrush);
    for (const auto& curve : drawn.curves) {
        const bool isSelected = Contains(selection_.curves, curve.id);
        if (sketch::SketchEditor::IsAxisLine(curve)) { // Drawn above, unless it is selected
            if (isSelected) {
                painter.setPen(QPen(selected, 3.0));
                painter.drawPath(PathThrough(WholeAxis(curve)));
            }
            continue;
        }
        painter.setPen(QPen(isSelected ? selected : curve.fixed ? projected : inkOf(freedom.curves, curve.id), isSelected ? 3.0 : 2.0,
                            curve.centerline ? Qt::DashDotLine : curve.construction ? Qt::DashLine : Qt::SolidLine));
        DrawCurve(painter, document::GeometryOf(drawn, curve));
        if (curve.kind == SketchCurveKind::ControlSpline) {
            painter.setPen(QPen(theme.faintText, 1.0, Qt::DotLine));
            painter.drawPath(PathThrough(document::GeometryOf(drawn, curve).points));
        }
    }
    for (const auto& text : drawn.texts) {
        const QColor color = Contains(selection_.points, text.anchor) ? selected : inkOf(freedom.points, text.anchor);
        painter.setPen(QPen(color, 1.0));
        painter.setBrush(QColor(color.red(), color.green(), color.blue(), 60));
        painter.drawPath(PathOf(text));
    }
    for (const auto& at : document::LoosePointsOf(drawn)) {
        const auto mark = std::find_if(drawn.points.begin(), drawn.points.end(), [&](const auto& p) { return p.at.u == at.u && p.at.v == at.v; });
        painter.setPen(QPen(mark == drawn.points.end() ? loose : inkOf(freedom.points, mark->id), 1.5));
        const QPointF center = ToScreen(at); // A cross, so that it stands out from the ends of lines
        painter.drawLine(center - QPointF(6.0, 0.0), center + QPointF(6.0, 0.0));
        painter.drawLine(center - QPointF(0.0, 6.0), center + QPointF(0.0, 6.0));
    }
    painter.setPen(Qt::NoPen);
    const auto hidden = document::HiddenPointsOf(drawn);
    for (const auto& point : drawn.points) {
        if (IsAxisEnd(point.id) || Contains(hidden, point.id)) {
            continue;
        }
        const bool isSelected = Contains(selection_.points, point.id);
        painter.setBrush(isSelected ? selected : point.fixed ? projected : inkOf(freedom.points, point.id));
        painter.drawEllipse(ToScreen(point.at), isSelected ? 5.0 : 3.0, isSelected ? 5.0 : 3.0);
    }

    painter.setBrush(Qt::NoBrush);
    if (openEndsShown_) {
        painter.setPen(QPen(theme.dark ? QColor(0xff, 0x7a, 0x7a) : QColor(0xd3, 0x2f, 0x2f), 2.5));
        for (const auto& at : editor_.OpenEnds()) {
            painter.drawEllipse(ToScreen(at), 9.0, 9.0);
        }
    }
    DrawDimensions(painter);
    for (const auto& label : Labels()) {
        const bool isSelected = Contains(selection_.constraints, label.constraint);
        const bool isHovered = hover_.constraint == label.constraint;
        painter.setPen(isSelected ? QPen(selected, 2.0) : isHovered ? QPen(theme.accent, 2.0) : QPen(theme.faintText, 1.0));
        painter.setBrush(isHovered ? theme.hover : label.isDimension ? theme.field : theme.surface);
        painter.drawRoundedRect(label.box, 3.0, 3.0);
        if (!label.icon.isEmpty()) {
            const double ratio = painter.device() ? painter.device()->devicePixelRatioF() : 1.0;
            painter.drawImage(label.box.adjusted(1.0, 1.0, -1.0, -1.0), SignOf(label.icon, ratio));
            continue;
        }
        painter.setPen(isSelected ? selected : theme.text);
        painter.drawText(label.box, Qt::AlignCenter, label.text);
    }

    DrawMarks(painter);
    painter.setBrush(Qt::NoBrush);
    DrawPreview(painter);
    if (boxFrom_ && dragging_) {
        painter.setPen(QPen(CurrentTheme().accent, 1.0, Qt::DashLine));
        painter.drawRect(QRectF(*boxFrom_, cursor_).normalized());
    }
}

} // namespace spark3d::ui::desktop
