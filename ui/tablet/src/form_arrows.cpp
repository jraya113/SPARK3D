#include "form_arrows.hpp"

#include "spark3d/viewport/viewport_widget.hpp"

#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace spark3d::ui::tablet {

namespace {

constexpr double kShortest = 0.15; // Of its whole length, when it is seen nearly from its end

kernel::Vec3 Along(const kernel::Vec3& from, const kernel::Vec3& way, double by) {
    return {from.x + by * way.x, from.y + by * way.y, from.z + by * way.z};
}

std::optional<viewport::ScreenPoint> OnScreen(const viewport::ViewportWidget& view, const kernel::Vec3& point) {
    return viewport::ProjectToScreen(view.CaptureCameraState(), view.width(), view.height(), point);
}

} // namespace

void FormArrows::Attach(viewport::ViewportWidget* view) {
    if (view_ == view) {
        return;
    }
    if (view_) {
        disconnect(view_, nullptr, this, nullptr);
    }
    view_ = view;
    Show({});
    if (view_) {
        connect(view_, &viewport::ViewportWidget::HandlesShown, this, &FormArrows::Show);
        connect(view_, &viewport::ViewportWidget::CameraChanged, this, &FormArrows::Changed);
    }
}

void FormArrows::Show(const std::vector<viewport::Handle>& handles) {
    if (handles.empty() && arrows_.empty()) {
        return;
    }
    arrows_.clear();
    std::ranges::copy_if(handles, std::back_inserter(arrows_),
                         [](const auto& handle) { return handle.kind == viewport::Handle::Kind::Distance; });
    if (std::ranges::find(arrows_, held_.id, &viewport::Handle::id) == arrows_.end()) {
        held_ = {};
    }
    emit Changed();
}

viewport::ScreenPoint FormArrows::PerMm(const viewport::Handle& arrow) const {
    const auto place = arrow.Place();
    const double mmPerPixel = view_ ? viewport::ModelPerPixel(view_->CaptureCameraState(), view_->height(), place) : 0.0;
    if (mmPerPixel <= 0.0) {
        return {};
    }
    const double reach = 10.0 * mmPerPixel;
    const auto from = OnScreen(*view_, place);
    const auto to = OnScreen(*view_, Along(place, arrow.direction, reach));
    if (!from || !to) {
        return {};
    }
    const viewport::ScreenPoint perMm{(to->x - from->x) / reach, (to->y - from->y) / reach};
    return std::hypot(perMm.x, perMm.y) * mmPerPixel > kShortest ? perMm : viewport::ScreenPoint{};
}

QVariantList FormArrows::List() const {
    QVariantList out;
    for (const auto& arrow : arrows_) {
        const auto perMm = PerMm(arrow);
        const bool isVisible = perMm.x != 0.0 || perMm.y != 0.0;
        const auto place = isVisible ? OnScreen(*view_, arrow.Place()) : std::nullopt;
        out << QVariantMap{{QStringLiteral("visible"), place.has_value()},
                           {QStringLiteral("x"), place ? place->x : 0.0},
                           {QStringLiteral("y"), place ? place->y : 0.0},
                           {QStringLiteral("angle"), std::atan2(perMm.y, perMm.x) * 180.0 / std::numbers::pi},
                           {QStringLiteral("name"), QString::fromStdString(arrow.id)}};
    }
    return out;
}

void FormArrows::press(int index, double x, double y) {
    held_ = {};
    if (index < 0 || index >= Count()) {
        return;
    }
    const auto& arrow = arrows_[static_cast<std::size_t>(index)];
    scale_ = PerMm(arrow);
    if (scale_.x != 0.0 || scale_.y != 0.0) {
        held_ = arrow;
        from_ = {x, y};
        value_ = arrow.value;
    }
}

void FormArrows::move(double x, double y) {
    if (held_.id.empty()) {
        return;
    }
    const double moved = ((x - from_.x()) * scale_.x + (y - from_.y()) * scale_.y) / (scale_.x * scale_.x + scale_.y * scale_.y);
    value_ = held_.value + moved / held_.travel;
    Tell(false);
}

void FormArrows::release() {
    if (!held_.id.empty() && value_ != held_.value) { // A mere tap changes nothing.
        Tell(true);
    }
    held_ = {};
}

void FormArrows::Tell(bool done) {
    if (view_) {
        const std::string id = held_.id; // The answer may take the arrow away.
        emit view_->HandleDragged(id, value_, 1.0 / (std::hypot(scale_.x, scale_.y) * std::abs(held_.travel)), done);
    }
}

} // namespace spark3d::ui::tablet
