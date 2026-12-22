#pragma once

#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <QPointer>
#include <QQuickPaintedItem>

namespace spark3d::ui::tablet {

/// Shows the open sketch in the QML interface.
class SketchView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(spark3d::ui::tablet::TabletBridge* bridge READ Bridge WRITE SetBridge NOTIFY BridgeChanged)

public:
    explicit SketchView(QQuickItem* parent = nullptr);

    [[nodiscard]] TabletBridge* Bridge() const { return bridge_; }
    void SetBridge(TabletBridge* bridge);
    void paint(QPainter* painter) override;

signals:
    void BridgeChanged();

private:
    QPointer<TabletBridge> bridge_;
};

} // namespace spark3d::ui::tablet
