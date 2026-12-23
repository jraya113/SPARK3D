#include "spark3d/ui/desktop/marking_menu_widget.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"
#include "theme.hpp"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QScreen>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr int kWidth = 440;
constexpr int kCenterY = 120;
constexpr double kDeadZone = 20.0;
constexpr double kBoxHeight = 30.0;
constexpr double kListGap = 6.0;
constexpr double kListWidth = 190.0;
constexpr double kListRow = 26.0;
constexpr double kIcon = 18.0;

} // namespace

MarkingMenuWidget::MarkingMenuWidget(QWidget* parent)
    : QWidget(parent) {
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
}

QPoint MarkingMenuWidget::Center() const noexcept {
    return {kWidth / 2, centerY_};
}

void MarkingMenuWidget::ShowAt(
    const QPoint& globalPos,
    shell::SelectionContext selection,
    shell::WorkbenchContext workbench,
    const QString& repeatLabel,
    const std::array<Entry, 8>* own) {
    const auto& reg = shell::CommandRegistry::Instance();
    sectorCommandIds_ = reg.GetMarkingMenuSectors(selection, workbench);
    for (std::size_t i = 0; i < 8; ++i) {
        const auto* cmd = reg.FindById(sectorCommandIds_[i]);
        sectorLabels_[i] = QString::fromStdString(cmd ? cmd->label : sectorCommandIds_[i]);
        sectorIcons_[i] = cmd ? MakeCadIcon(QString::fromStdString(cmd->iconName)) : QIcon();
    }
    if (own) {
        Surround(*own);
    }
    list_.clear();
    if (!repeatLabel.isEmpty()) {
        list_.push_back({QStringLiteral("edit.repeat"), repeatLabel});
    }
    if (workbench != shell::WorkbenchContext::ActiveSketch) {
        list_.push_back({QStringLiteral("select.other"), tr("Select Other...")});
        list_.push_back({QStringLiteral("select.more"), tr("Select More...")});
        list_.push_back({QStringLiteral("view.previous"), tr("Previous View")});
        if (std::find(sectorCommandIds_.begin(), sectorCommandIds_.end(), "view.iso") == sectorCommandIds_.end()) {
            list_.push_back({QStringLiteral("view.iso"), tr("Home View")});
        }
    }
    Open(globalPos);
}

void MarkingMenuWidget::ShowEntries(const QPoint& globalPos, const std::array<Entry, 8>& around, const std::vector<Entry>& list) {
    Surround(around);
    list_.clear();
    for (const auto& entry : list) {
        list_.push_back({entry.command, entry.label});
    }
    Open(globalPos);
}

void MarkingMenuWidget::Surround(const std::array<Entry, 8>& around) {
    for (std::size_t i = 0; i < 8; ++i) {
        sectorCommandIds_[i] = around[i].command.toStdString();
        sectorLabels_[i] = around[i].label;
        sectorIcons_[i] = around[i].icon.isEmpty() ? QIcon() : MakeCadIcon(around[i].icon);
    }
}

void MarkingMenuWidget::Open(const QPoint& globalPos) {
    activeSector_ = -1;
    activeItem_ = -1;
    opening_ = true;
    const int listHeight = static_cast<int>(kListRow * static_cast<double>(list_.size()) + 8.0);
    const auto* on = QGuiApplication::screenAt(globalPos);
    const QRect room = on ? on->availableGeometry() : QRect();
    const bool above = on && globalPos.y() + kCenterY + listHeight > room.bottom() && globalPos.y() - kCenterY - listHeight >= room.top();
    centerY_ = above ? listHeight + kCenterY : kCenterY;
    listTop_ = above ? 1.0 : 2.0 * kCenterY + kListGap;
    setFixedSize(kWidth, 2 * kCenterY + static_cast<int>(kListGap) + listHeight);
    move(globalPos - Center());
    show();
    raise();
    setFocus();
    update();
}

QRectF MarkingMenuWidget::SectorBox(int sector) const {
    // Distance of each label from the center: across for its nearest edge, down for its middle.
    constexpr std::array<double, 8> kAcross{0.0, 40.0, 52.0, 40.0, 0.0, -40.0, -52.0, -40.0};
    constexpr std::array<double, 8> kDown{-92.0, -48.0, 0.0, 48.0, 92.0, 48.0, 0.0, -48.0};
    const auto i = static_cast<std::size_t>(sector);
    const double wide = kIcon + 24.0 + fontMetrics().horizontalAdvance(sectorLabels_[i]);
    const double x = kAcross[i] > 0.0 ? kAcross[i] : kAcross[i] < 0.0 ? kAcross[i] - wide : -0.5 * wide;
    return {Center().x() + x, Center().y() + kDown[i] - 0.5 * kBoxHeight, wide, kBoxHeight};
}

QRectF MarkingMenuWidget::ListBox(int item) const {
    return {0.5 * (kWidth - kListWidth), listTop_ + kListRow * item, kListWidth, kListRow};
}

void MarkingMenuWidget::UpdateActive(const QPoint& localPos) {
    int sector = -1;
    int item = -1;
    const bool onList = listTop_ > Center().y() ? localPos.y() >= listTop_ : localPos.y() < listTop_ + kListRow * static_cast<double>(list_.size());
    if (!opening_ && onList) {
        for (int i = 0; i < static_cast<int>(list_.size()); ++i) {
            if (ListBox(i).contains(localPos)) {
                item = i;
            }
        }
    } else if (const QPoint d = localPos - Center(); std::hypot(d.x(), d.y()) >= kDeadZone) {
        sector = shell::CommandRegistry::SectorIndexForVector(d.x(), d.y());
        if (sectorCommandIds_[static_cast<std::size_t>(sector)].empty()) {
            sector = -1;
        }
    }
    if (sector != activeSector_ || item != activeItem_) {
        activeSector_ = sector;
        activeItem_ = item;
        update();
    }
}

void MarkingMenuWidget::paintEvent(QPaintEvent*) {
    const Theme& theme = CurrentTheme();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center = Center();
    p.setPen(QPen(theme.border, 5.0));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, kDeadZone - 4.0, kDeadZone - 4.0);
    if (activeSector_ >= 0) {
        // The part of the ring that points at the active command
        const QRectF ring(center.x() - kDeadZone + 4.0, center.y() - kDeadZone + 4.0,
                          2.0 * kDeadZone - 8.0, 2.0 * kDeadZone - 8.0);
        p.setPen(QPen(theme.accent, 5.0, Qt::SolidLine, Qt::FlatCap));
        p.drawArc(ring, static_cast<int>((90.0 - activeSector_ * 45.0 - 22.5) * 16.0), 45 * 16);
    }

    for (int i = 0; i < 8; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if (sectorCommandIds_[index].empty()) {
            continue;
        }
        const QRectF box = SectorBox(i);
        const bool active = i == activeSector_;
        p.setPen(QPen(active ? theme.accent : theme.border, active ? 1.6 : 1.0));
        p.setBrush(active ? theme.hover : theme.surface);
        p.drawRoundedRect(box, 4.0, 4.0);
        sectorIcons_[index].paint(&p, QRectF(box.x() + 7.0, box.center().y() - 0.5 * kIcon, kIcon, kIcon).toRect());
        p.setPen(theme.text);
        p.drawText(box.adjusted(kIcon + 13.0, 0.0, 0.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, sectorLabels_[index]);
    }

    if (list_.empty()) {
        return;
    }
    p.setPen(QPen(theme.border, 1.0));
    p.setBrush(theme.surface);
    p.drawRoundedRect(ListBox(0).united(ListBox(static_cast<int>(list_.size()) - 1)).adjusted(-1.0, -1.0, 1.0, 1.0), 3.0, 3.0);
    for (int i = 0; i < static_cast<int>(list_.size()); ++i) {
        if (i == activeItem_) {
            p.fillRect(ListBox(i), theme.hover);
        }
        p.setPen(theme.text);
        p.drawText(ListBox(i).adjusted(12.0, 0.0, 0.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft,
                   list_[static_cast<std::size_t>(i)].label);
    }
}

void MarkingMenuWidget::mousePressEvent(QMouseEvent* event) {
    opening_ = false;
    UpdateActive(event->position().toPoint());
}

void MarkingMenuWidget::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() == Qt::NoButton) {
        opening_ = false;
    }
    UpdateActive(event->position().toPoint());
}

void MarkingMenuWidget::mouseReleaseEvent(QMouseEvent* event) {
    UpdateActive(event->position().toPoint());
    if (opening_ && activeSector_ < 0) {
        opening_ = false; // A plain right-click leaves the menu open.
        return;
    }
    hide();
    if (activeSector_ >= 0) {
        emit CommandTriggered(QString::fromStdString(sectorCommandIds_[static_cast<std::size_t>(activeSector_)]));
    } else if (activeItem_ >= 0) {
        emit CommandTriggered(list_[static_cast<std::size_t>(activeItem_)].command);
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
