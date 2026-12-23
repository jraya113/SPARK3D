#include "place_tool.hpp"

#include "spark3d/viewport/viewport_widget.hpp"

#include <QCursor>
#include <QMenu>
#include <QMouseEvent>

#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;

namespace {

Vec3 QuarterTurn(const Vec3& v, int axis) {
    switch (axis) {
    case 0: return {v.x, -v.z, v.y};
    case 1: return {v.z, v.y, -v.x};
    default: return {-v.y, v.x, v.z};
    }
}

} // namespace

void PlaceTool::SetViewport(viewport::ViewportWidget* viewport) {
    Finish();
    viewport_ = viewport;
}

void PlaceTool::Start(const kernel::Shape& shape, const kernel::BoundingBox& bounds, const QString& name, Drop drop) {
    Finish();
    if (!viewport_) {
        return;
    }
    const auto box = viewport_->VisibleBox();
    depth_ = box ? Vec3{0.5 * (box->min.x + box->max.x), 0.5 * (box->min.y + box->max.y), 0.5 * (box->min.z + box->max.z)} : Vec3{};
    held_ = {0.5 * (bounds.min.x + bounds.max.x), 0.5 * (bounds.min.y + bounds.max.y), 0.5 * (bounds.min.z + bounds.max.z)};
    normal_ = {0.0, 0.0, 1.0};
    xDir_ = {1.0, 0.0, 0.0};
    drop_ = std::move(drop);
    name_ = name;
    versions_.clear();
    isPressed_ = false;
    viewport_->SetWindowSelect(false);
    viewport_->SetHanging({shape}); // Shows it whole in an empty assembly, before the pointer has a place in the model.
    pointer_ = viewport_->mapFromGlobal(QCursor::pos());
    if (!viewport_->rect().contains(pointer_.toPoint())) {
        pointer_ = QPointF(0.5 * viewport_->width(), 0.5 * viewport_->height());
    }
    viewport_->MoveHanging(Place());
    viewport_->setFocus(); // For Esc
    emit Message(tr("Click to place %1. Each click adds one more. Right-click to turn it, Esc ends.").arg(name_));
}

void PlaceTool::OfferVersions(const QStringList& versions, const QString& current, std::function<void(const QString&)> choose) {
    versions_ = versions;
    version_ = current;
    chooseVersion_ = std::move(choose);
}

void PlaceTool::Finish() {
    if (!std::exchange(drop_, nullptr)) {
        return;
    }
    if (viewport_) {
        viewport_->SetHanging({});
        viewport_->SetWindowSelect(true);
    }
    emit Message(tr("Ready"));
}

kernel::Plane3 PlaceTool::Place() const {
    const Vec3 at = viewport_ ? viewport_->PointAtDepthOf(pointer_, depth_) : depth_;
    const Vec3& x = xDir_;
    const Vec3& z = normal_;
    const Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    const Vec3& h = held_;
    return {{at.x - (h.x * x.x + h.y * y.x + h.z * z.x), at.y - (h.x * x.y + h.y * y.y + h.z * z.y),
             at.z - (h.x * x.z + h.y * y.z + h.z * z.z)},
            normal_, xDir_};
}

bool PlaceTool::OnMouse(const QMouseEvent& event) {
    if (!IsRunning() || !viewport_ || viewport_->CurrentNavigationTool() != viewport::NavigationTool::None) {
        return false;
    }
    switch (event.type()) {
    case QEvent::MouseMove:
        if ((event.buttons() & ~Qt::LeftButton) != 0) {
            return false; // The view pans or turns.
        }
        pointer_ = event.position();
        viewport_->MoveHanging(Place());
        return true;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: // Two quick clicks are two parts.
        if (event.button() != Qt::LeftButton) {
            return false;
        }
        isPressed_ = true;
        pressed_ = event.position();
        return true;
    case QEvent::MouseButtonRelease:
        if (event.button() != Qt::LeftButton || !std::exchange(isPressed_, false)) {
            return false;
        }
        pointer_ = event.position();
        if ((pointer_ - pressed_).manhattanLength() < 5.0) {
            Put(Place(), false);
        }
        return true;
    default: return false;
    }
}

void PlaceTool::Put(const kernel::Plane3& place, bool grounded) {
    const Drop drop = drop_; // It may end the tool.
    if (!drop(place, grounded)) {
        Finish();
    } else if (IsRunning()) {
        emit Message(tr("Placed %1. Click to add one more, Esc ends.").arg(name_));
    }
}

void PlaceTool::Turn(int axis) {
    if (IsRunning() && viewport_) {
        normal_ = QuarterTurn(normal_, axis);
        xDir_ = QuarterTurn(xDir_, axis);
        viewport_->MoveHanging(Place());
    }
}

void PlaceTool::PlaceAtOrigin() {
    if (IsRunning()) {
        Put({}, true);
    }
}

void PlaceTool::ShowMenu(const QPoint& at) {
    auto* menu = new QMenu(viewport_);
    menu->setObjectName(QStringLiteral("placeMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("OK"), this, &PlaceTool::Finish);
    menu->addAction(tr("Place Grounded at Origin"), this, &PlaceTool::PlaceAtOrigin);
    menu->addSeparator();
    menu->addAction(tr("Rotate X 90°"), this, [this]() { Turn(0); });
    menu->addAction(tr("Rotate Y 90°"), this, [this]() { Turn(1); });
    menu->addAction(tr("Rotate Z 90°"), this, [this]() { Turn(2); });
    if (versions_.size() > 1) {
        auto* versions = menu->addMenu(tr("Version"));
        for (const auto& version : versions_) {
            auto* action = versions->addAction(version, this, [this, version]() {
                const auto choose = chooseVersion_; // It starts the tool anew.
                choose(version);
            });
            action->setCheckable(true);
            action->setChecked(version == version_);
        }
    }
    menu->popup(at);
}

} // namespace spark3d::ui::desktop
