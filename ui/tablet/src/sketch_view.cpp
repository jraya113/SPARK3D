#include "spark3d/ui/tablet/sketch_view.hpp"

namespace spark3d::ui::tablet {

SketchView::SketchView(QQuickItem* parent)
    : QQuickPaintedItem(parent) {
    setOpaquePainting(false); // The model shows through.
}

void SketchView::SetBridge(TabletBridge* bridge) {
    if (bridge_ == bridge) {
        return;
    }
    if (bridge_) {
        disconnect(bridge_, nullptr, this, nullptr);
    }
    bridge_ = bridge;
    if (bridge_) {
        connect(bridge_, &TabletBridge::SketchUpdated, this, [this]() { update(); });
        connect(bridge_, &TabletBridge::CameraUpdated, this, [this]() { update(); });
    }
    emit BridgeChanged();
    update();
}

void SketchView::paint(QPainter* painter) {
    if (bridge_) {
        bridge_->PaintSketch(*painter, static_cast<int>(width()), static_cast<int>(height()));
    }
}

} // namespace spark3d::ui::tablet
