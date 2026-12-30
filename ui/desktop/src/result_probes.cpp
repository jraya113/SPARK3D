#include "result_probes.hpp"

#include "simulation.hpp"
#include "spark3d/simulation/body_cut.hpp"
#include "spark3d/simulation/probe_reading.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QCursor>
#include <QEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using simulation::Quantity;
using simulation::StudyKind;

namespace {

Vec3 Plus(const Vec3& a, const Vec3& b, double factor = 1.0) {
    return {a.x + factor * b.x, a.y + factor * b.y, a.z + factor * b.z};
}

Vec3 Mixed(const std::vector<Vec3>& points, const std::array<int, 3>& corners, const std::array<double, 3>& weights) {
    Vec3 out;
    for (std::size_t i = 0; i < 3; ++i) {
        out = Plus(out, points[static_cast<std::size_t>(corners[i])], weights[i]);
    }
    return out;
}

struct Sight {
    Vec3 from;
    Vec3 direction;
};

/// The line of sight through a place in the view.
Sight SightThrough(const viewport::CameraState& camera, const QSizeF& view, const QPointF& at) {
    const auto axes = viewport::AxesOf(camera);
    const Vec3 eye{camera.position[0], camera.position[1], camera.position[2]};
    const double x = at.x() - 0.5 * view.width();
    const double y = 0.5 * view.height() - at.y();
    if (camera.parallelProjection) {
        const double perPixel = 2.0 * camera.parallelScale / view.height();
        // Starts far behind the camera, because the model may reach past it.
        const Vec3 start = Plus(eye, axes.forward, -1.0e3 * camera.parallelScale);
        return {Plus(Plus(start, axes.right, x * perPixel), axes.up, y * perPixel), axes.forward};
    }
    const double perPixel = 2.0 * std::tan(0.5 * camera.viewAngle * std::numbers::pi / 180.0) / view.height();
    return {eye, Plus(Plus(axes.forward, axes.right, x * perPixel), axes.up, y * perPixel)};
}

constexpr double kClickRoom = 4.0; // Pixels that the pointer may move during a click

} // namespace

ResultProbes::ResultProbes(Simulation& simulation)
    : QObject(&simulation),
      simulation_(simulation) {}

void ResultProbes::SetOn(bool on) {
    auto* view = simulation_.View();
    if (!view || on == on_) {
        return;
    }
    on_ = on;
    if (on) {
        view->installEventFilter(this); // Comes before the filter of the workspace.
        view->setMouseTracking(true);
        view->setCursor(Qt::CrossCursor);
        emit simulation_.workspace_.StatusMessage(tr("Point at the result to read it, and click to keep a probe. Esc ends it."));
    } else {
        view->removeEventFilter(this);
        view->unsetCursor();
        if (hint_) {
            hint_->hide();
        }
    }
}

void ResultProbes::SetShown(viewport::ResultSurface surface, std::vector<Vec3> rest) {
    shown_ = std::move(surface);
    rest_ = std::move(rest);
}

void ResultProbes::ForgetShown() {
    shown_ = {};
    rest_.clear();
    if (hint_) {
        hint_->hide();
    }
}

std::optional<ResultProbes::Found> ResultProbes::At(const QPointF& pointer) const {
    const auto* view = simulation_.View();
    if (!view || rest_.size() != shown_.points.size() || shown_.triangles.empty()) {
        return std::nullopt;
    }
    const auto sight = SightThrough(view->CaptureCameraState(), view->size(), pointer);
    const auto hit = simulation::FirstHit(shown_.points, shown_.triangles, sight.from, sight.direction);
    // A cut in front of the surface hides it. Probes are for the surface.
    if (const auto cut = simulation::FirstHit(shown_.points, shown_.flatTriangles, sight.from, sight.direction); !hit || (cut && cut->distance < hit->distance)) {
        return std::nullopt;
    }
    Found found{Mixed(rest_, hit->points, hit->weights), 0.0};
    for (std::size_t i = 0; i < 3; ++i) {
        found.value += hit->weights[i] * shown_.values[static_cast<std::size_t>(hit->points[i])];
    }
    return found;
}

void ResultProbes::Keep(const Found& found) {
    const auto* solved = simulation_.CurrentResult();
    const auto* study = simulation_.editor_.Get().Active();
    if (!solved || !study) {
        return;
    }
    const auto place = simulation::ClosestOnSurface(solved->result, {}, found.rest);
    if (!place) {
        return;
    }
    std::string body = study->bodyId;
    for (const auto& part : solved->result.parts) {
        const auto node = static_cast<std::size_t>(place->nodes[0]);
        if (node >= part.nodes.begin && node < part.nodes.end) {
            body = part.bodyId;
        }
    }
    auto changed = *study;
    int next = simulation_.editor_.Get().nextId;
    int number = 1;
    const auto name = [&number]() { return tr("Probe %1").arg(number).toStdString(); };
    while (std::ranges::find(changed.probes, name(), &simulation::Probe::name) != changed.probes.end()) {
        ++number;
    }
    changed.probes.push_back({next++, name(), body, place->at});
    simulation_.Store(std::move(changed), next, tr("Added a probe. Its value is in the browser and on the model."));
}

QString ResultProbes::ValueOf(const simulation::Probe& probe) const {
    const auto* solved = simulation_.CurrentResult();
    if (!solved || simulation_.quantity_->count() == 0) {
        return {};
    }
    const auto quantity = static_cast<Quantity>(simulation_.quantity_->currentData().toInt());
    const auto kind = solved->result.study.kind;
    if (kind == StudyKind::Vibration || kind == StudyKind::Buckling) {
        return {}; // Their movements have no size.
    }
    const auto value = simulation::ReadProbe(solved->result, static_cast<std::size_t>(std::max(0, simulation_.step_->currentIndex())), quantity, probe);
    return value ? QStringLiteral("%1 %2").arg(QString::fromStdString(simulation::NumberText(*value)), QString::fromUtf8(simulation::UnitOf(quantity))).trimmed()
                 : QString();
}

void ResultProbes::AddTo(viewport::ResultSurface& surface, const std::vector<double>& values, std::size_t step, double scale, const QString& symbol) const {
    const auto* solved = simulation_.CurrentResult();
    const auto* study = simulation_.editor_.Get().Active();
    if (!solved || !study || values.empty()) {
        return;
    }
    const auto& result = solved->result;
    const auto& moved = result.steps[step].displacement;
    for (const auto& probe : study->probes) {
        const auto place = simulation::ClosestOnSurface(result, probe.bodyId, probe.at);
        if (!place) {
            continue;
        }
        Vec3 at = place->at;
        if (!moved.empty()) {
            at = Plus(at, Mixed(moved, place->nodes, place->weights), scale);
        }
        const double value = simulation::ValueAt(values, *place);
        const QString text = QStringLiteral("%1: %2 %3").arg(QString::fromStdString(probe.name), QString::fromStdString(simulation::NumberText(value)), symbol);
        // A point of its own, which no triangle uses, so that the text moves with the body
        surface.points.push_back(at);
        surface.values.push_back(value);
        surface.markers.push_back({at, text.trimmed().toStdString(), static_cast<int>(surface.points.size()) - 1});
    }
}

void ResultProbes::Hint(const QPointF& pointer, const std::optional<Found>& found) {
    auto* view = simulation_.View();
    if (!found) {
        if (hint_) {
            hint_->hide();
        }
        return;
    }
    if (!hint_) {
        hint_ = new QLabel(simulation_.ViewHost());
        hint_->setObjectName(QStringLiteral("probeHint"));
        hint_->setAttribute(Qt::WA_TransparentForMouseEvents);
        hint_->setStyleSheet(QStringLiteral("QLabel { background: white; color: #1f2a37; border: 1px solid #38424e; border-radius: 3px; padding: 2px 6px; }"));
    }
    const QString title = simulation_.quantity_->currentText();
    const auto quantity = static_cast<Quantity>(simulation_.quantity_->currentData().toInt());
    hint_->setText(QStringLiteral("%1: %2 %3").arg(title, QString::fromStdString(simulation::NumberText(found->value)), QString::fromUtf8(simulation::UnitOf(quantity))).trimmed());
    hint_->adjustSize();
    hint_->move(view->mapTo(simulation_.ViewHost(), pointer.toPoint()) + QPoint(16, 12));
    hint_->show();
    hint_->raise();
}

bool ResultProbes::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        if (mouse->buttons() == Qt::NoButton) {
            Hint(mouse->position(), At(mouse->position()));
            return true;
        }
        break;
    }
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            pressed_ = mouse->position();
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && pressed_) {
            const QPointF way = mouse->position() - *std::exchange(pressed_, std::nullopt);
            if (const auto found = At(mouse->position()); found && std::hypot(way.x(), way.y()) <= kClickRoom) {
                Keep(*found);
            }
            return true;
        }
        break;
    }
    case QEvent::KeyPress:
        if (static_cast<const QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            simulation_.probe_->setChecked(false);
            return true;
        }
        break;
    case QEvent::Leave: Hint({}, std::nullopt); break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
