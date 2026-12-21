#pragma once

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QString>

namespace spark3d::ui::desktop {

/// Renders crisp HiDPI minimalist CAD linework icons (zero external asset files required).
inline QIcon MakeCadIcon(const QString& name, int size = 28, const QColor& accent = QColor(QStringLiteral("#2563eb"))) {
    constexpr int dpr = 2;
    QPixmap pm(size * dpr, size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor ink(QStringLiteral("#1f2937"));
    const QColor soft(QStringLiteral("#dbeafe"));
    const double s = static_cast<double>(size);
    QPen pen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);

    if (name == QLatin1String("box")) {
        // Isometric cube
        p.setBrush(soft);
        QPolygonF top({{s * 0.5, s * 0.14}, {s * 0.84, s * 0.32}, {s * 0.5, s * 0.50}, {s * 0.16, s * 0.32}});
        p.drawPolygon(top);
        p.setBrush(QColor(QStringLiteral("#bfdbfe")));
        QPolygonF left({{s * 0.16, s * 0.32}, {s * 0.5, s * 0.50}, {s * 0.5, s * 0.86}, {s * 0.16, s * 0.68}});
        p.drawPolygon(left);
        p.setBrush(QColor(QStringLiteral("#93c5fd")));
        QPolygonF right({{s * 0.5, s * 0.50}, {s * 0.84, s * 0.32}, {s * 0.84, s * 0.68}, {s * 0.5, s * 0.86}});
        p.drawPolygon(right);
    } else if (name == QLatin1String("cylinder")) {
        p.setBrush(QColor(QStringLiteral("#bfdbfe")));
        p.drawRect(QRectF(s * 0.24, s * 0.28, s * 0.52, s * 0.46));
        p.setBrush(soft);
        p.drawEllipse(QRectF(s * 0.24, s * 0.16, s * 0.52, s * 0.22));
        p.setBrush(QColor(QStringLiteral("#93c5fd")));
        p.drawArc(QRectF(s * 0.24, s * 0.63, s * 0.52, s * 0.22), 180 * 16, 180 * 16);
    } else if (name == QLatin1String("extrude")) {
        p.setBrush(soft);
        p.drawRoundedRect(QRectF(s * 0.20, s * 0.50, s * 0.60, s * 0.32), 2, 2);
        p.setPen(QPen(accent, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(s * 0.50, s * 0.60), QPointF(s * 0.50, s * 0.16));
        p.drawLine(QPointF(s * 0.50, s * 0.16), QPointF(s * 0.36, s * 0.30));
        p.drawLine(QPointF(s * 0.50, s * 0.16), QPointF(s * 0.64, s * 0.30));
    } else if (name == QLatin1String("fillet")) {
        QPainterPath path;
        path.moveTo(s * 0.18, s * 0.80);
        path.lineTo(s * 0.18, s * 0.48);
        path.quadTo(s * 0.18, s * 0.18, s * 0.48, s * 0.18);
        path.lineTo(s * 0.82, s * 0.18);
        p.setPen(QPen(accent, 2.4, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path);
        p.setPen(QPen(QColor(QStringLiteral("#94a3b8")), 1.2, Qt::DashLine));
        p.drawLine(QPointF(s * 0.18, s * 0.48), QPointF(s * 0.18, s * 0.18));
        p.drawLine(QPointF(s * 0.18, s * 0.18), QPointF(s * 0.48, s * 0.18));
    } else if (name == QLatin1String("chamfer")) {
        QPainterPath path;
        path.moveTo(s * 0.18, s * 0.80);
        path.lineTo(s * 0.18, s * 0.46);
        path.lineTo(s * 0.46, s * 0.18);
        path.lineTo(s * 0.82, s * 0.18);
        p.setPen(QPen(accent, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    } else if (name == QLatin1String("hole")) {
        p.setBrush(soft);
        p.drawRoundedRect(QRectF(s * 0.16, s * 0.24, s * 0.68, s * 0.52), 3, 3);
        p.setBrush(QColor(QStringLiteral("#1e293b")));
        p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.16, s * 0.16);
    } else if (name == QLatin1String("shell")) {
        p.setBrush(soft);
        p.drawRoundedRect(QRectF(s * 0.16, s * 0.20, s * 0.68, s * 0.60), 2, 2);
        p.setBrush(Qt::white);
        p.setPen(QPen(accent, 1.6));
        p.drawRoundedRect(QRectF(s * 0.28, s * 0.20, s * 0.44, s * 0.46), 1, 1);
    } else if (name == QLatin1String("sketch")) {
        p.setPen(QPen(QColor(QStringLiteral("#1e7e34")), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawRect(QRectF(s * 0.18, s * 0.22, s * 0.52, s * 0.52));
        p.setBrush(QColor(QStringLiteral("#dcfce7")));
        p.drawEllipse(QPointF(s * 0.70, s * 0.30), s * 0.14, s * 0.14);
    } else if (name == QLatin1String("fx")) {
        QFont f = p.font();
        f.setPixelSize(static_cast<int>(s * 0.56));
        f.setItalic(true);
        f.setBold(true);
        p.setFont(f);
        p.setPen(accent);
        p.drawText(QRectF(0, 0, s, s), Qt::AlignCenter, QStringLiteral("fx"));
    } else if (name == QLatin1String("undo")) {
        p.setPen(QPen(accent, 2.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawArc(QRectF(s * 0.20, s * 0.30, s * 0.60, s * 0.50), 20 * 16, 150 * 16);
        p.drawLine(QPointF(s * 0.20, s * 0.50), QPointF(s * 0.20, s * 0.28));
        p.drawLine(QPointF(s * 0.20, s * 0.50), QPointF(s * 0.40, s * 0.50));
    } else if (name == QLatin1String("redo")) {
        p.setPen(QPen(accent, 2.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawArc(QRectF(s * 0.20, s * 0.30, s * 0.60, s * 0.50), 10 * 16, 150 * 16);
        p.drawLine(QPointF(s * 0.80, s * 0.50), QPointF(s * 0.80, s * 0.28));
        p.drawLine(QPointF(s * 0.80, s * 0.50), QPointF(s * 0.60, s * 0.50));
    } else if (name == QLatin1String("plane")) {
        p.setBrush(QColor(QStringLiteral("#fef3c7")));
        p.setPen(QPen(QColor(QStringLiteral("#d97706")), 1.4));
        QPolygonF q({{s * 0.22, s * 0.68}, {s * 0.42, s * 0.24}, {s * 0.80, s * 0.32}, {s * 0.60, s * 0.76}});
        p.drawPolygon(q);
    } else if (name == QLatin1String("axis")) {
        p.setPen(QPen(QColor(QStringLiteral("#dc2626")), 2.0, Qt::DashDotLine, Qt::RoundCap));
        p.drawLine(QPointF(s * 0.16, s * 0.78), QPointF(s * 0.84, s * 0.22));
    } else if (name == QLatin1String("folder")) {
        p.setBrush(QColor(QStringLiteral("#fde68a")));
        p.setPen(QPen(QColor(QStringLiteral("#b45309")), 1.3));
        p.drawRoundedRect(QRectF(s * 0.14, s * 0.28, s * 0.72, s * 0.52), 2, 2);
        p.drawRect(QRectF(s * 0.14, s * 0.22, s * 0.30, s * 0.12));
    } else if (name == QLatin1String("fit")) {
        p.setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawRect(QRectF(s * 0.24, s * 0.24, s * 0.52, s * 0.52));
        p.drawLine(QPointF(s * 0.14, s * 0.14), QPointF(s * 0.30, s * 0.14));
        p.drawLine(QPointF(s * 0.14, s * 0.14), QPointF(s * 0.14, s * 0.30));
        p.drawLine(QPointF(s * 0.86, s * 0.86), QPointF(s * 0.70, s * 0.86));
        p.drawLine(QPointF(s * 0.86, s * 0.86), QPointF(s * 0.86, s * 0.70));
    } else if (name == QLatin1String("viz")) {
        QRadialGradient g(s * 0.42, s * 0.38, s * 0.38);
        g.setColorAt(0.0, Qt::white);
        g.setColorAt(0.55, QColor(QStringLiteral("#60a5fa")));
        g.setColorAt(1.0, QColor(QStringLiteral("#1e3a8a")));
        p.setBrush(g);
        p.setPen(QPen(ink, 1.1));
        p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.34, s * 0.34);
    } else if (name == QLatin1String("delete")) {
        p.setPen(QPen(QColor(QStringLiteral("#dc2626")), 2.1, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(s * 0.24, s * 0.24), QPointF(s * 0.76, s * 0.76));
        p.drawLine(QPointF(s * 0.76, s * 0.24), QPointF(s * 0.24, s * 0.76));
    } else if (name == QLatin1String("revolve")) {
        p.setPen(QPen(QColor(QStringLiteral("#dc2626")), 1.2, Qt::DashDotLine));
        p.drawLine(QPointF(s * 0.50, s * 0.14), QPointF(s * 0.50, s * 0.86));
        p.setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(s * 0.18, s * 0.30, s * 0.64, s * 0.42), 200 * 16, 280 * 16);
        p.setBrush(soft);
        p.drawRect(QRectF(s * 0.54, s * 0.28, s * 0.22, s * 0.32));
    } else if (name == QLatin1String("sweep")) {
        QPainterPath path;
        path.moveTo(s * 0.18, s * 0.78);
        path.cubicTo(s * 0.20, s * 0.35, s * 0.55, s * 0.65, s * 0.78, s * 0.22);
        p.setPen(QPen(accent, 2.6, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path);
        p.setBrush(soft);
        p.setPen(QPen(ink, 1.2));
        p.drawEllipse(QPointF(s * 0.18, s * 0.78), s * 0.11, s * 0.11);
    } else if (name == QLatin1String("loft")) {
        p.setBrush(soft);
        p.setPen(QPen(ink, 1.3));
        p.drawEllipse(QRectF(s * 0.24, s * 0.16, s * 0.52, s * 0.20));
        p.drawRect(QRectF(s * 0.16, s * 0.62, s * 0.68, s * 0.20));
        p.setPen(QPen(accent, 1.6));
        p.drawLine(QPointF(s * 0.24, s * 0.26), QPointF(s * 0.16, s * 0.62));
        p.drawLine(QPointF(s * 0.76, s * 0.26), QPointF(s * 0.84, s * 0.62));
    } else if (name == QLatin1String("line")) {
        p.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(s * 0.18, s * 0.80), QPointF(s * 0.82, s * 0.20));
        p.setBrush(accent);
        p.drawEllipse(QPointF(s * 0.18, s * 0.80), s * 0.08, s * 0.08);
        p.drawEllipse(QPointF(s * 0.82, s * 0.20), s * 0.08, s * 0.08);
    } else if (name == QLatin1String("circle")) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.9));
        p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.32, s * 0.32);
        p.setBrush(accent);
        p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.07, s * 0.07);
    } else if (name == QLatin1String("arc")) {
        p.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(s * 0.16, s * 0.20, s * 0.68, s * 0.68), 20 * 16, 140 * 16);
        p.setBrush(accent);
        p.drawEllipse(QPointF(s * 0.50, s * 0.54), s * 0.06, s * 0.06);
    } else if (name == QLatin1String("spline")) {
        QPainterPath path;
        path.moveTo(s * 0.14, s * 0.72);
        path.cubicTo(s * 0.36, s * 0.06, s * 0.64, s * 0.94, s * 0.86, s * 0.28);
        p.setPen(QPen(accent, 2.1, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path);
    } else if (name == QLatin1String("rect")) {
        p.setBrush(soft);
        p.setPen(QPen(ink, 1.8));
        p.drawRect(QRectF(s * 0.16, s * 0.24, s * 0.68, s * 0.52));
    } else if (name == QLatin1String("dimension")) {
        p.setPen(QPen(accent, 1.7));
        p.drawLine(QPointF(s * 0.16, s * 0.24), QPointF(s * 0.16, s * 0.76));
        p.drawLine(QPointF(s * 0.84, s * 0.24), QPointF(s * 0.84, s * 0.76));
        p.drawLine(QPointF(s * 0.16, s * 0.50), QPointF(s * 0.84, s * 0.50));
    } else if (name == QLatin1String("trim")) {
        p.setPen(QPen(ink, 1.8));
        p.drawLine(QPointF(s * 0.16, s * 0.80), QPointF(s * 0.84, s * 0.20));
        p.setPen(QPen(QColor(QStringLiteral("#dc2626")), 1.8, Qt::DashLine));
        p.drawLine(QPointF(s * 0.50, s * 0.16), QPointF(s * 0.82, s * 0.82));
    } else if (name == QLatin1String("mirror")) {
        p.setPen(QPen(QColor(QStringLiteral("#dc2626")), 1.3, Qt::DashDotLine));
        p.drawLine(QPointF(s * 0.50, s * 0.12), QPointF(s * 0.50, s * 0.88));
        p.setBrush(soft);
        p.setPen(QPen(ink, 1.3));
        p.drawRect(QRectF(s * 0.16, s * 0.28, s * 0.24, s * 0.44));
        p.drawRect(QRectF(s * 0.60, s * 0.28, s * 0.24, s * 0.44));
    } else if (name == QLatin1String("stl")) {
        p.setBrush(QColor(QStringLiteral("#fef3c7")));
        p.setPen(QPen(QColor(QStringLiteral("#b45309")), 1.5));
        p.drawRoundedRect(QRectF(s * 0.14, s * 0.22, s * 0.72, s * 0.56), 3, 3);
        QFont f = p.font();
        f.setPixelSize(static_cast<int>(s * 0.30));
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRectF(0, 0, s, s), Qt::AlignCenter, QStringLiteral("STL"));
    } else {
        // Clean geometric CAD node fallback
        p.setBrush(soft);
        p.setPen(QPen(accent, 1.6));
        p.drawRoundedRect(QRectF(s * 0.20, s * 0.20, s * 0.60, s * 0.60), 4, 4);
        p.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.14, s * 0.14);
    }

    return QIcon(pm);
}

} // namespace spark3d::ui::desktop
