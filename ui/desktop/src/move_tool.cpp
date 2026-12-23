#include "move_tool.hpp"

#include "spark3d/viewport/viewport_widget.hpp"

#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Plane3;
using kernel::Vec3;

namespace {

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Plus(const Vec3& a, const Vec3& b, double factor = 1.0) {
    return {a.x + factor * b.x, a.y + factor * b.y, a.z + factor * b.z};
}

Vec3 Unit(const Vec3& v) {
    const double length = std::sqrt(Dot(v, v));
    return length > 0.0 ? Vec3{v.x / length, v.y / length, v.z / length} : Vec3{0.0, 0.0, 1.0};
}

/// `v` turned around `axis` of length one.
Vec3 Turned(const Vec3& v, const Vec3& axis, double radians) {
    const double c = std::cos(radians);
    const double s = std::sin(radians);
    const Vec3 across = Cross(axis, v);
    const double along = Dot(axis, v) * (1.0 - c);
    return {v.x * c + across.x * s + axis.x * along, v.y * c + across.y * s + axis.y * along, v.z * c + across.z * s + axis.z * along};
}

/// Where a motion brings a point.
Vec3 Moved(const Plane3& motion, const Vec3& p) {
    const Vec3 y = Cross(motion.normal, motion.xDir);
    return Plus(Plus(Plus(motion.origin, motion.xDir, p.x), y, p.y), motion.normal, p.z);
}

Vec3 MiddleOf(const kernel::BoundingBox& box) {
    return {0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
}

Plane3 MotionOf(const MoveTool::Motions& motions, const std::string& body) {
    const auto found = motions.find(body);
    return found == motions.end() ? Plane3{} : found->second;
}

} // namespace

/// The ring around a part that turns. Inside it, a drag turns the part any way. On the ring it turns in the
/// plane of the screen, and on the marks at the sides around one direction of the screen only.
class TurnRing final : public QWidget {
public:
    TurnRing(QWidget* parent, std::function<void(double, double, double)> turn, std::function<void(bool)> hold,
             std::function<void(QPoint)> click)
        : QWidget(parent), turn_(std::move(turn)), hold_(std::move(hold)), click_(std::move(click)) {
        setObjectName(QStringLiteral("turnRing"));
        setMouseTracking(true);
        setAttribute(Qt::WA_NoSystemBackground);
    }

    void Place(const QPointF& middle, double radius) {
        radius_ = radius;
        const int half = static_cast<int>(std::ceil(radius + kReach));
        setGeometry(static_cast<int>(middle.x()) - half, static_cast<int>(middle.y()) - half, 2 * half, 2 * half);
        setMask(QRegion(rect(), QRegion::Ellipse));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF middle = Middle();
        for (const auto& [color, width] : {std::pair{QColor(255, 255, 255, 170), 4.0}, std::pair{QColor(20, 90, 200), 1.6}}) {
            painter.setPen(QPen(color, width));
            painter.drawEllipse(middle, radius_, radius_);
            for (const QPointF& way : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)}) {
                painter.drawLine(middle + way * (radius_ - kMark), middle + way * (radius_ + kMark));
            }
            painter.drawLine(middle - QPointF(6, 0), middle + QPointF(6, 0));
            painter.drawLine(middle - QPointF(0, 6), middle + QPointF(0, 6));
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }
        grip_ = GripAt(event->position());
        last_ = pressed_ = event->position();
        moved_ = false;
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (!event->buttons().testFlag(Qt::LeftButton)) {
            const Grip grip = GripAt(event->position());
            setCursor(grip == Grip::Any ? Qt::SizeAllCursor : grip == Grip::Roll ? Qt::CrossCursor : grip == Grip::Across ? Qt::SizeHorCursor : Qt::SizeVerCursor);
            event->setAccepted(event->buttons() == Qt::NoButton);
            return;
        }
        if (!moved_ && (event->position() - pressed_).manhattanLength() < 5.0) {
            return;
        }
        if (!std::exchange(moved_, true)) {
            hold_(true);
        }
        const QPointF by = event->position() - last_;
        const double degrees = 180.0 / (std::numbers::pi * std::max(20.0, radius_)); // The surface follows the pointer.
        switch (grip_) {
        case Grip::Any: turn_(by.x() * degrees, by.y() * degrees, 0.0); break;
        case Grip::Across: turn_(by.x() * degrees, 0.0, 0.0); break;
        case Grip::Down: turn_(0.0, by.y() * degrees, 0.0); break;
        case Grip::Roll: {
            const QPointF from = last_ - Middle();
            const QPointF to = event->position() - Middle();
            turn_(0.0, 0.0, -std::remainder(std::atan2(to.y(), to.x()) - std::atan2(from.y(), from.x()), 2.0 * std::numbers::pi) * 180.0 / std::numbers::pi);
            break;
        }
        }
        last_ = event->position();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            moved_ ? hold_(false) : click_(mapToParent(event->pos()));
        }
    }

private:
    enum class Grip { Any, Across, Down, Roll };
    static constexpr double kReach = 16.0; // Beside the ring that still grabs it
    static constexpr double kMark = 9.0;

    [[nodiscard]] QPointF Middle() const { return QPointF(0.5 * width(), 0.5 * height()); }
    [[nodiscard]] Grip GripAt(const QPointF& at) const {
        const QPointF from = at - Middle();
        const double distance = std::hypot(from.x(), from.y());
        if (distance < radius_ - 8.0) {
            return Grip::Any;
        }
        return std::abs(from.y()) < 12.0 ? Grip::Across : std::abs(from.x()) < 12.0 ? Grip::Down : Grip::Roll;
    }

    std::function<void(double, double, double)> turn_; // To the right, down and against the clock, in degrees
    std::function<void(bool)> hold_;
    std::function<void(QPoint)> click_;
    double radius_ = 60.0;
    Grip grip_ = Grip::Any;
    QPointF pressed_;
    QPointF last_;
    bool moved_ = false;
};

MoveTool::MoveTool(Host host, QObject* parent) : QObject(parent), host_(std::move(host)) {}

MoveTool::~MoveTool() = default;

void MoveTool::SetViewport(viewport::ViewportWidget* viewport) {
    Finish();
    viewport_ = viewport;
}

void MoveTool::Start(Mode mode, const std::vector<std::string>& selected) {
    Finish();
    if (!viewport_) {
        return;
    }
    mode_ = mode;
    bodies_.clear();
    std::copy_if(selected.begin(), selected.end(), std::back_inserter(bodies_), host_.isPart);
    viewport_->SetWindowSelect(false);
    viewport_->setFocus();
    emit Message(mode == Mode::Move ? tr("Drag a part to where you want it. Its relationships wait until the next update. Esc ends.")
                                    : tr("Click a part, then drag inside or on the ring to turn it. Esc ends."));
    PlaceRing();
}

void MoveTool::Finish() {
    if (std::exchange(mode_, Mode::None) == Mode::None) {
        return;
    }
    isDragging_ = false;
    TakeRingAway();
    if (viewport_) {
        viewport_->SetWindowSelect(true);
    }
    emit Message(tr("Ready"));
}

void MoveTool::Grab(const std::string& body, const Vec3& at) {
    if (!host_.isPart(body)) {
        emit Message(tr("Only placed parts can be moved."));
        return;
    }
    if (std::find(bodies_.begin(), bodies_.end(), body) == bodies_.end()) {
        bodies_ = {body};
    }
    if (mode_ == Mode::Rotate) {
        PlaceRing();
        return;
    }
    start_ = host_.now();
    grabbed_ = at;
    isDragging_ = true;
}

void MoveTool::DragTo(const Vec3& to) {
    if (!isDragging_) {
        return;
    }
    auto motions = start_;
    for (const auto& body : bodies_) {
        auto motion = MotionOf(start_, body);
        motion.origin = Plus(Plus(motion.origin, to), grabbed_, -1.0);
        motions[body] = motion;
    }
    host_.show(motions, false);
}

void MoveTool::Drop() {
    if (std::exchange(isDragging_, false)) {
        host_.show(host_.now(), true);
    }
}

void MoveTool::Choose(const std::string& body) {
    if (IsRunning() && !body.empty() && host_.isPart(body)) {
        bodies_ = {body};
        PlaceRing();
    }
}

void MoveTool::PlaceRing() {
    const auto box = mode_ == Mode::Rotate && viewport_ && !bodies_.empty() ? host_.box(bodies_.front()) : std::nullopt;
    if (!box) {
        TakeRingAway();
        return;
    }
    if (!ring_) {
        ring_ = new TurnRing(viewport_,
                             [this](double right, double down, double roll) {
                                 const auto camera = viewport_->CaptureCameraState();
                                 const Vec3 eye{camera.position[0] - camera.focalPoint[0], camera.position[1] - camera.focalPoint[1],
                                                camera.position[2] - camera.focalPoint[2]};
                                 const Vec3 toEye = Unit(eye);
                                 const Vec3 side = Unit(Cross({camera.viewUp[0], camera.viewUp[1], camera.viewUp[2]}, toEye));
                                 const Vec3 up = Cross(toEye, side);
                                 TurnBy(up, right);
                                 TurnBy(side, down);
                                 TurnBy(toEye, roll);
                             },
                             [this](bool begins) {
                                 if (!begins) {
                                     host_.show(host_.now(), true);
                                     PlaceRing();
                                 }
                             },
                             [this](const QPoint& at) { ClickThroughRing(at); });
        ring_->show();
    }
    const auto motion = MotionOf(host_.now(), bodies_.front());
    const Vec3 middle = Moved(motion, MiddleOf(*box));
    const auto camera = viewport_->CaptureCameraState();
    const double half = 0.5 * std::sqrt(std::pow(box->SizeX(), 2) + std::pow(box->SizeY(), 2) + std::pow(box->SizeZ(), 2));
    // The size of a pixel at the part tells how large the part is on the screen.
    const Vec3 a = viewport_->PointAtDepthOf({0.0, 0.0}, middle);
    const Vec3 b = viewport_->PointAtDepthOf({100.0, 0.0}, middle);
    const Vec3 across = Plus(b, a, -1.0);
    const double pixel = std::max(1.0e-9, std::sqrt(Dot(across, across)) / 100.0);
    const Vec3 toEye = Unit({camera.position[0] - camera.focalPoint[0], camera.position[1] - camera.focalPoint[1],
                             camera.position[2] - camera.focalPoint[2]});
    const Vec3 right = Unit(across);
    const Vec3 up = Cross(toEye, right);
    const Vec3 from = Plus(middle, a, -1.0);
    const QPointF at(Dot(from, right) / pixel, -Dot(from, up) / pixel);
    ring_->Place(at, std::clamp(half / pixel, 45.0, 0.45 * std::min(viewport_->width(), viewport_->height())));
    ring_->raise();
}

void MoveTool::TurnBy(const Vec3& axis, double degrees) {
    const auto box = bodies_.empty() || degrees == 0.0 ? std::nullopt : host_.box(bodies_.front());
    if (!box) {
        return;
    }
    auto motions = host_.now();
    const Vec3 middle = Moved(MotionOf(motions, bodies_.front()), MiddleOf(*box));
    const double radians = degrees * std::numbers::pi / 180.0;
    for (const auto& body : bodies_) {
        auto motion = MotionOf(motions, body);
        motion.normal = Unit(Turned(motion.normal, axis, radians));
        const Vec3 x = Turned(motion.xDir, axis, radians);
        motion.xDir = Unit(Plus(x, motion.normal, -Dot(x, motion.normal)));
        motion.origin = Plus(middle, Turned(Plus(motion.origin, middle, -1.0), axis, radians));
        motions[body] = motion;
    }
    host_.show(motions, false);
}

void MoveTool::TakeRingAway() {
    if (ring_) {
        ring_->hide();
        ring_->deleteLater(); // It may be the one that reports a click now.
        ring_ = nullptr;
    }
}

void MoveTool::ClickThroughRing(const QPoint& at) {
    if (viewport_) {
        Choose(viewport_->ItemAt(at.x(), at.y(), viewport::SelectionFilter::Bodies).bodyId);
    }
}

void MoveTool::ShowMenu(const QPoint& at) {
    auto* menu = new QMenu(viewport_);
    menu->setObjectName(QStringLiteral("moveMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("OK"), this, &MoveTool::Finish);
    menu->addSeparator();
    const auto add = [&](const QString& text, Mode mode) {
        auto* action = menu->addAction(text, this, [this, mode]() { Start(mode, std::vector<std::string>(bodies_)); });
        action->setCheckable(true);
        action->setChecked(mode_ == mode);
    };
    add(tr("Free Move"), Mode::Move);
    add(tr("Free Rotate"), Mode::Rotate);
    menu->popup(at);
}

} // namespace spark3d::ui::desktop
