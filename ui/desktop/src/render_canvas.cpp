#include "render_canvas.hpp"

#include "theme.hpp"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec3;
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kDegreesPerPixel = 0.4;
constexpr double kSteepest = 89.0;

Vec3 Of(const std::array<double, 3>& a) { return {a[0], a[1], a[2]}; }
std::array<double, 3> Of(const Vec3& a) { return {a.x, a.y, a.z}; }
Vec3 Plus(const Vec3& a, const Vec3& b, double factor = 1.0) { return {a.x + factor * b.x, a.y + factor * b.y, a.z + factor * b.z}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Unit(const Vec3& a) {
    const double length = std::sqrt(Dot(a, a));
    return length > 0.0 ? Vec3{a.x / length, a.y / length, a.z / length} : a;
}

struct Axes {
    Vec3 ahead;
    Vec3 right;
    Vec3 up;
    double distance = 1.0;
};
Axes AxesOf(const viewport::CameraState& camera) {
    const Vec3 way = Plus(Of(camera.focalPoint), Of(camera.position), -1.0);
    Axes axes;
    axes.distance = std::max(1.0e-9, std::sqrt(Dot(way, way)));
    axes.ahead = Unit(way);
    axes.right = Unit(Cross(axes.ahead, Of(camera.viewUp)));
    axes.up = Cross(axes.right, axes.ahead);
    return axes;
}

} // namespace

RenderCanvas::RenderCanvas(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("renderCanvas"));
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(80, 60);
}

void RenderCanvas::SetCamera(const viewport::CameraState& camera) {
    camera_ = camera;
    emit CameraChanged();
}

void RenderCanvas::Fit(const kernel::BoundingBox& box) {
    const Vec3 middle{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
    const Vec3 size = Plus(box.max, box.min, -1.0);
    const double radius = std::max(1.0e-3, 0.5 * std::sqrt(Dot(size, size)));
    const Axes axes = AxesOf(camera_);
    const QRectF rect = PictureRect();
    const double aspect = rect.height() > 0.0 ? rect.width() / rect.height() : 1.0;
    const double up = std::tan(0.5 * camera_.viewAngle * kRadians);
    const double narrow = std::atan(up * std::min(1.0, aspect));
    const double distance = 1.05 * radius / std::sin(narrow);
    camera_.focalPoint = Of(middle);
    camera_.position = Of(Plus(middle, axes.ahead, -distance));
    camera_.parallelScale = 1.05 * radius / std::min(1.0, aspect);
    emit CameraChanged();
}

void RenderCanvas::OrbitBy(double azimuthDegrees, double elevationDegrees) {
    const Axes axes = AxesOf(camera_);
    // The direction to the right is level or nearly so, even when looking straight down.
    const double azimuth = std::atan2(axes.right.y, axes.right.x) + 0.5 * std::numbers::pi - azimuthDegrees * kRadians;
    const double elevation = std::clamp(std::asin(std::clamp(-axes.ahead.z, -1.0, 1.0)) + elevationDegrees * kRadians,
                                        -kSteepest * kRadians, kSteepest * kRadians);
    const Vec3 ahead{std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth), -std::sin(elevation)};
    camera_.position = Of(Plus(Of(camera_.focalPoint), ahead, -axes.distance));
    camera_.viewUp = {0.0, 0.0, 1.0};
    emit CameraChanged();
}

void RenderCanvas::PanBy(double dx, double dy) {
    const Axes axes = AxesOf(camera_);
    const double half = camera_.parallelProjection ? camera_.parallelScale : axes.distance * std::tan(0.5 * camera_.viewAngle * kRadians);
    const double perPixel = 2.0 * half / std::max(1.0, PictureRect().height());
    const Vec3 move = Plus(Plus({}, axes.right, -dx * perPixel), axes.up, dy * perPixel);
    camera_.position = Of(Plus(Of(camera_.position), move));
    camera_.focalPoint = Of(Plus(Of(camera_.focalPoint), move));
    emit CameraChanged();
}

void RenderCanvas::ZoomAt(const QPointF& at, double factor) {
    const Axes axes = AxesOf(camera_);
    const QRectF rect = PictureRect();
    const double half = camera_.parallelProjection ? camera_.parallelScale : axes.distance * std::tan(0.5 * camera_.viewAngle * kRadians);
    const double perPixel = 2.0 * half / std::max(1.0, rect.height());
    const QPointF off = at - rect.center();
    const Vec3 fixed = Plus(Plus(Of(camera_.focalPoint), axes.right, off.x() * perPixel), axes.up, -off.y() * perPixel);
    const auto nearer = [&](const std::array<double, 3>& p) { return Of(Plus(fixed, Plus(Of(p), fixed, -1.0), factor)); };
    camera_.position = nearer(camera_.position);
    camera_.focalPoint = nearer(camera_.focalPoint);
    camera_.parallelScale *= factor;
    emit CameraChanged();
}

void RenderCanvas::SetAspect(double aspect) {
    if (aspect != aspect_) {
        aspect_ = aspect;
        emit Resized();
        update();
    }
}

void RenderCanvas::SetByTouch(bool on) {
    byTouch_ = on;
    emit Resized();
}

void RenderCanvas::SetMargins(const QMarginsF& margins) {
    if (margins != margins_) {
        margins_ = margins;
        if (byTouch_) {
            emit Resized();
            emit Redrawn();
        }
    }
}

QRectF RenderCanvas::PictureRect() const {
    QRectF all(rect());
    if (byTouch_) {
        all = all.marginsRemoved(margins_);
        if (all.width() < 1.0 || all.height() < 1.0) {
            return {};
        }
    }
    if (aspect_ <= 0.0 || all.isEmpty()) {
        return all;
    }
    const QSizeF size = QSizeF(aspect_, 1.0).scaled(all.size(), Qt::KeepAspectRatio);
    return {all.center() - QPointF(0.5 * size.width(), 0.5 * size.height()), size};
}

void RenderCanvas::ShowPicture(const QImage& picture) {
    picture_ = picture;
    update();
    emit Redrawn();
}

void RenderCanvas::ShowMark(const QImage& mark) {
    if (mark_.isNull() && mark.isNull()) {
        return;
    }
    mark_ = mark;
    update();
    emit Redrawn();
}

void RenderCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    Paint(painter);
}

void RenderCanvas::PaintCopy(QPainter& painter, const QSize& wanted) {
    if (size() != wanted) {
        // Another size needs another picture, which must not be started while this one is painted.
        QMetaObject::invokeMethod(this, [this, wanted]() {
            if (byTouch_ && size() != wanted) {
                resize(wanted);
                emit Resized(); // A hidden widget hears of its new size only when it is shown.
                emit Redrawn();
            }
        }, Qt::QueuedConnection);
    }
    Paint(painter);
}

void RenderCanvas::Paint(QPainter& painter) {
    // The tablet has colors of its own.
    painter.fillRect(rect(), byTouch_ ? QColor(0xdf, 0xe4, 0xea) : CurrentTheme().surface);
    if (picture_.isNull()) {
        return;
    }
    const QRectF place = PictureRect();
    if (picture_.hasAlphaChannel()) {
        // A chessboard shows what is transparent.
        constexpr int kSquare = 12;
        QPixmap squares(2 * kSquare, 2 * kSquare);
        squares.fill(QColor(0xd6, 0xd9, 0xdd));
        QPainter pattern(&squares);
        pattern.fillRect(0, 0, kSquare, kSquare, Qt::white);
        pattern.fillRect(kSquare, kSquare, kSquare, kSquare, Qt::white);
        pattern.end();
        painter.fillRect(place, QBrush(squares));
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(place, picture_);
    if (!mark_.isNull()) {
        painter.drawImage(place, mark_);
    }
}

void RenderCanvas::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    emit Resized();
}

void RenderCanvas::mousePressEvent(QMouseEvent* event) {
    pressedAt_ = lastAt_ = event->position();
    dragged_ = false;
}

void RenderCanvas::mouseMoveEvent(QMouseEvent* event) {
    const QPointF at = event->position();
    if (event->buttons() == Qt::NoButton ||
        (!dragged_ && (at - pressedAt_).manhattanLength() < QApplication::startDragDistance())) {
        return;
    }
    dragged_ = true;
    const QPointF by = at - lastAt_;
    lastAt_ = at;
    const bool pan = (event->buttons() & (Qt::MiddleButton | Qt::RightButton)) != 0;
    if (pan != ((event->modifiers() & Qt::ShiftModifier) != 0)) {
        PanBy(by.x(), by.y());
    } else {
        TurnBy(by);
    }
}

void RenderCanvas::TurnBy(const QPointF& by) {
    OrbitBy(by.x() * kDegreesPerPixel, by.y() * kDegreesPerPixel);
}

void RenderCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (!dragged_ && event->button() == Qt::LeftButton) {
        Tap(event->position());
    }
}

void RenderCanvas::Tap(const QPointF& at) {
    const QRectF place = PictureRect();
    if (place.contains(at)) {
        const QPointF inside = at - place.topLeft();
        emit Clicked(inside.x() / place.width(), inside.y() / place.height());
    }
}

void RenderCanvas::wheelEvent(QWheelEvent* event) {
    ZoomAt(event->position(), std::pow(0.85, event->angleDelta().y() / 120.0));
    event->accept();
}

} // namespace spark3d::ui::desktop
