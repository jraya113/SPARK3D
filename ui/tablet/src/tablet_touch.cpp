// Turning, moving, dragging and drawing with fingers and the pen.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/viewport/exploded_view.hpp"
#include "tablet_bridge_parts.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::ui::tablet {

using viewport::SelectionKind;

namespace {

constexpr double kDegreesPerPixel = 0.35;

} // namespace

void TabletBridge::orbit(double dx, double dy) {
    if (RenderOpen()) {
        host_->TurnRender(dx, dy);
    } else if (!SheetOpen()) {
        OnView([=](auto& view) { view.OrbitUpright(-dx * kDegreesPerPixel, dy * kDegreesPerPixel); });
    }
}

bool TabletBridge::Exploded() const {
    return spread_ > 0.0 || (viewport_ && viewport_->ShowsExplodedView());
}

void TabletBridge::setSpread(double percent) {
    percent = std::max(0.0, percent);
    if (percent == spread_) {
        return;
    }
    const auto shifts = percent > 0.0 ? viewport::ExplodedShifts(session_, percent) : std::vector<viewport::BodyShift>{};
    if (percent > 0.0 && shifts.empty()) {
        ShowToast(tr("This model is a single part."));
        return;
    }
    if (section_ && percent > 0.0) {
        toggleSection(); // The plane belongs to the parts in their places.
    }
    spread_ = percent;
    OnView([&shifts](auto& view) { view.SetExplodedView(shifts); });
    if (shifts.empty()) {
        fitAll(); // The parts need less room again.
    }
    emit SpreadUpdated();
    emit HandleUpdated();
}

void TabletBridge::PutArrowsAway() {
    // They stand where the bodies are in the model, not where the exploded view draws them.
    if (Exploded() && edit_.Active() && !edit_.HasResult()) {
        StartEdit(EditKind::None);
    }
}

void TabletBridge::grab(double x, double y) {
    if (PageOpen()) {
        return;
    }
    std::vector<std::string> bodies;
    if (!viewOnly_ && Kind() == SelectionKind::Body && !measuring_ && !PanelOpen() && !edit_.HasResult()) {
        const auto features = session_.ListFeatures();
        for (const auto& id : SelectedIds()) {
            if (Exploded() || document::ComponentOfBody(features, id).component) {
                bodies.push_back(id);
            }
        }
    }
    OnView([&](auto& view) { view.GrabBody(x, y, bodies); });
}

void TabletBridge::dragTo(double x, double y, double dx, double dy) {
    if (RenderOpen()) {
        host_->TurnRender(dx, dy);
    } else if (!SheetOpen()) {
        OnView([=](auto& view) { view.DragOrOrbit(x, y, -dx * kDegreesPerPixel, dy * kDegreesPerPixel); });
    }
}

void TabletBridge::drop() {
    OnView([](auto& view) { view.DropBody(); });
}

void TabletBridge::pan(double dx, double dy) {
    if (PageOpen()) {
        host_->PanPage(dx, dy);
        emit PageRedrawn();
    } else {
        OnView([=](auto& view) { view.PanByPixels(dx, dy); });
    }
}

void TabletBridge::zoom(double x, double y, double factor) {
    if (factor <= 0.0) {
        return;
    }
    if (PageOpen()) {
        host_->ZoomPage(x, y, factor);
        emit PageRedrawn();
    } else {
        OnView([=](auto& view) { view.ZoomAt(x, y, factor); });
    }
}

void TabletBridge::drawStart(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragStart, x, y);
    }
}

void TabletBridge::drawMove(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragMove, x, y);
        emit PageRedrawn();
    }
}

void TabletBridge::drawEnd(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragEnd, x, y);
    }
}

void TabletBridge::drawCancel(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragCancel, x, y);
    }
}

} // namespace spark3d::ui::tablet
