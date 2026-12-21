#include "spark3d/ui/desktop/marking_menu_widget.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>

#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

MarkingMenuWidget::MarkingMenuWidget(QWidget* parent)
    : QWidget(parent) {
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    const int size = kMenuRadius * 2 + 24;
    setFixedSize(size, size);
}

void MarkingMenuWidget::ShowAt(
    const QPoint& globalPos,
    shell::SelectionContext selection,
    shell::WorkbenchContext workbench) {
    const auto& reg = shell::CommandRegistry::Instance();
    sectorCommandIds_ = reg.GetMarkingMenuSectors(selection, workbench);
    for (std::size_t i = 0; i < 8; ++i) {
        const auto* cmd = reg.FindById(sectorCommandIds_[i]);
        sectorLabels_[i] = cmd ? QString::fromStdString(cmd->label) : QString::fromStdString(sectorCommandIds_[i]);
    }
    activeSector_ = -1;
    move(globalPos.x() - width() / 2, globalPos.y() - height() / 2);
    show();
    raise();
    setFocus();
    update();
}

void MarkingMenuWidget::UpdateSectorFromPos(const QPoint& localPos) {
    const QPoint c(width() / 2, height() / 2);
    const double dx = localPos.x() - c.x();
    const double dy = localPos.y() - c.y();
    const double dist = std::hypot(dx, dy);
    const int next = (dist < kInnerDeadZone)
                         ? -1
                         : shell::CommandRegistry::SectorIndexForVector(dx, dy);
    if (next != activeSector_) {
        activeSector_ = next;
        update();
    }
}

void MarkingMenuWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center(width() * 0.5, height() * 0.5);
    const QRectF outerRect(center.x() - kMenuRadius, center.y() - kMenuRadius,
                           kMenuRadius * 2.0, kMenuRadius * 2.0);

    // Subtle translucent ring backdrop
    p.setPen(QPen(QColor(148, 163, 184, 180), 1.2));
    p.setBrush(QColor(24, 34, 48, 215));
    p.drawEllipse(outerRect);

    // Highlight active sector wedge (0=N at 90 deg Qt angle, clockwise 45 deg per sector).
    if (activeSector_ >= 0 && activeSector_ < 8) {
        const double centerCompassDeg = activeSector_ * 45.0;
        const int qtStartAngle = static_cast<int>((90.0 - centerCompassDeg - 22.5) * 16.0);
        const int qtSpanAngle = 45 * 16;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(42, 114, 201, 210));
        p.drawPie(outerRect, qtStartAngle, qtSpanAngle);
    }

    // Center dead-zone circle
    p.setPen(QPen(QColor(203, 213, 225, 200), 1.2));
    p.setBrush(QColor(15, 23, 42, 240));
    p.drawEllipse(center, kInnerDeadZone, kInnerDeadZone);

    // Sector labels
    QFont f = font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    for (int i = 0; i < 8; ++i) {
        const double rad = (i * 45.0) * (std::numbers::pi / 180.0);
        const double labelR = kMenuRadius * 0.68;
        const QPointF pt(center.x() + std::sin(rad) * labelR,
                         center.y() - std::cos(rad) * labelR);
        const QRectF box(pt.x() - 40.0, pt.y() - 12.0, 80.0, 24.0);
        p.setPen(i == activeSector_ ? QColor(255, 255, 255) : QColor(226, 232, 240));
        p.drawText(box, Qt::AlignCenter | Qt::TextWordWrap, sectorLabels_[static_cast<std::size_t>(i)]);
    }
}

void MarkingMenuWidget::mouseMoveEvent(QMouseEvent* event) {
    UpdateSectorFromPos(event->position().toPoint());
}

void MarkingMenuWidget::mouseReleaseEvent(QMouseEvent* event) {
    UpdateSectorFromPos(event->position().toPoint());
    const int sector = activeSector_;
    hide();
    if (sector >= 0 && sector < 8) {
        emit CommandTriggered(QString::fromStdString(sectorCommandIds_[static_cast<std::size_t>(sector)]));
    }
}

void MarkingMenuWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QWidget::keyPressEvent(event);
}

} // namespace spark3d::ui::desktop
