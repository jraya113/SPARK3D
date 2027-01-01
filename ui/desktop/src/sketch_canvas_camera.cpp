// The camera of the open sketch, and where its places are on the screen.
#include "sketch_canvas.hpp"

#include "sketch_canvas_parts.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCoreApplication>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::ui::desktop {

using namespace detail;
using kernel::ProfileCurve;
using kernel::Vec2;
using kernel::Vec3;

namespace {

constexpr double kFill = 0.75;       // Of the view, by what is in it after a fit
constexpr double kEmptyHalf = 45.0;  // Millimetres to each side of the origin in an empty document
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

} // namespace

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
        if (!sketch::SketchEditor::IsDatumLine(curve)) { // It may run far from everything else.
            include(document::GeometryOf(editor_.Data(), curve));
        }
    }
    for (const auto& text : editor_.Data().texts) {
        for (const auto& curve : document::OutlinesOf(editor_.Data(), text)) {
            include(curve);
        }
    }
    for (const auto& point : document::LoosePointsOf(editor_.Data())) {
        points.push_back(InModel(point));
    }
    if (!points.empty() && editor_.Data().curves.empty()) {
        points.push_back(InModel({0.0, 0.0})); // Where most sketches start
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
        return IsEndless(curve) || std::all_of(samples.begin(), samples.end(), shows);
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

} // namespace spark3d::ui::desktop
