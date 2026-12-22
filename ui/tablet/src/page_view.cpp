#include "spark3d/ui/tablet/page_view.hpp"

namespace spark3d::ui::tablet {

PageView::PageView(QQuickItem* parent)
    : QQuickPaintedItem(parent) {
    setOpaquePainting(false); // The model shows through.
}

void PageView::SetBridge(TabletBridge* bridge) {
    if (bridge_ == bridge) {
        return;
    }
    if (bridge_) {
        disconnect(bridge_, nullptr, this, nullptr);
    }
    bridge_ = bridge;
    if (bridge_) {
        connect(bridge_, &TabletBridge::PageRedrawn, this, [this]() { update(); });
        connect(bridge_, &TabletBridge::CameraUpdated, this, [this]() { update(); });
    }
    emit BridgeChanged();
    update();
}

void PageView::paint(QPainter* painter) {
    if (bridge_) {
        bridge_->PaintPage(*painter, static_cast<int>(width()), static_cast<int>(height()));
    }
}

} // namespace spark3d::ui::tablet
