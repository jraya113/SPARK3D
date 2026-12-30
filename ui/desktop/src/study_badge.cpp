#include "study_badge.hpp"

#include "theme.hpp"

#include <QCoreApplication>
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QTreeWidgetItem>

namespace spark3d::ui::desktop {

using simulation::ItemStatus;
using simulation::StudyStatus;

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("Simulation", text);
}

QColor ColorOf(StudyBadge badge) {
    switch (badge) {
    case StudyBadge::Check:
    case StudyBadge::BoltRunning: return {0x2e, 0x9e, 0x44};
    case StudyBadge::BoltReady: return {0xe0, 0xa0, 0x00};
    case StudyBadge::Question: return {0x2f, 0x6f, 0xc8};
    case StudyBadge::Cross:
    case StudyBadge::BoltFailed: return {0xd0, 0x30, 0x2a};
    case StudyBadge::None: break;
    }
    return {};
}

/// The sign in a square with sides from 0 to 10.
QPainterPath ShapeOf(StudyBadge badge) {
    QPainterPath path;
    switch (badge) {
    case StudyBadge::Check: path.addPolygon(QPolygonF({{1.0, 5.5}, {4.0, 8.5}, {9.0, 1.8}})); break;
    case StudyBadge::Cross:
        path.moveTo(2.0, 2.0);
        path.lineTo(8.0, 8.0);
        path.moveTo(8.0, 2.0);
        path.lineTo(2.0, 8.0);
        break;
    case StudyBadge::Question:
        path.moveTo(2.6, 3.4);
        path.cubicTo(2.6, 0.4, 7.6, 0.4, 7.6, 3.2);
        path.cubicTo(7.6, 5.0, 5.1, 4.8, 5.1, 6.6);
        path.moveTo(5.1, 9.0);
        path.lineTo(5.1, 9.1);
        break;
    case StudyBadge::BoltReady:
    case StudyBadge::BoltRunning:
    case StudyBadge::BoltFailed:
        path.addPolygon(QPolygonF({{6.4, 0.6}, {2.0, 5.8}, {4.8, 5.8}, {3.6, 9.6}, {8.2, 4.2}, {5.4, 4.2}, {6.4, 0.6}}));
        break;
    case StudyBadge::None: break;
    }
    return path;
}

} // namespace

StudyBadge BadgeOf(StudyStatus status) {
    switch (status) {
    case StudyStatus::Incomplete: return StudyBadge::Question;
    case StudyStatus::BrokenLink: return StudyBadge::Cross;
    case StudyStatus::NeedsSolve: return StudyBadge::BoltReady;
    case StudyStatus::Solving: return StudyBadge::BoltRunning;
    case StudyStatus::Solved: return StudyBadge::Check;
    case StudyStatus::Failed: return StudyBadge::BoltFailed;
    }
    return StudyBadge::None;
}

StudyBadge BadgeOf(ItemStatus status) {
    switch (status) {
    case ItemStatus::Valid: return StudyBadge::Check;
    case ItemStatus::Incomplete: return StudyBadge::Question;
    case ItemStatus::BrokenLink: return StudyBadge::Cross;
    case ItemStatus::Suppressed: break;
    }
    return StudyBadge::None;
}

QIcon WithBadge(const QIcon& icon, StudyBadge badge) {
    if (badge == StudyBadge::None) {
        return icon;
    }
    const bool bolt = badge == StudyBadge::BoltReady || badge == StudyBadge::BoltRunning || badge == StudyBadge::BoltFailed;
    QIcon out;
    for (const int size : {16, 32, 48}) { // For screens with 1, 2 and 3 pixels in each point
        QPixmap picture = icon.pixmap(QSize(size, size), 1.0);
        QPainter painter(&picture);
        painter.setRenderHint(QPainter::Antialiasing);
        const double side = 0.66 * size;
        painter.translate(size - side, size - side);
        painter.scale(0.1 * side, 0.1 * side);
        // A white sign on a disc of its color, with a rim that keeps it apart from the icon
        painter.setPen(QPen(CurrentTheme().surface, 1.0));
        painter.setBrush(ColorOf(badge));
        painter.drawEllipse(QPointF(5.0, 5.0), 4.7, 4.7);
        painter.translate(5.0, 5.0);
        painter.scale(0.62, 0.62);
        painter.translate(-5.0, -5.0);
        const auto shape = ShapeOf(badge);
        if (bolt) {
            painter.fillPath(shape, Qt::white);
        } else {
            painter.strokePath(shape, QPen(Qt::white, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        painter.end();
        out.addPixmap(picture);
    }
    return out;
}

QString TextOf(const simulation::Readiness& readiness) {
    const QString reason = readiness.reason.empty() ? QString() : QStringLiteral(" %1.").arg(QString::fromStdString(readiness.reason));
    switch (readiness.status) {
    case StudyStatus::Incomplete: return Tr("Something is missing.") + reason;
    case StudyStatus::BrokenLink: return Tr("Something it uses is gone.") + reason;
    case StudyStatus::NeedsSolve: return Tr("Ready to simulate.") + reason;
    case StudyStatus::Solving: return Tr("Being calculated.");
    case StudyStatus::Solved: return Tr("Solved.");
    case StudyStatus::Failed: return Tr("The last calculation failed.") + reason;
    }
    return {};
}

void MarkSuppressed(QTreeWidgetItem& row) {
    QFont font = row.font(0);
    font.setStrikeOut(true);
    row.setFont(0, font);
    row.setForeground(0, CurrentTheme().faintText);
    row.setToolTip(0, row.toolTip(0) + QLatin1Char('\n') + Tr("Suppressed: the calculation leaves it out."));
}

} // namespace spark3d::ui::desktop
