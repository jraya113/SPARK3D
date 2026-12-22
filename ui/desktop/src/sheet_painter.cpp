#include "sheet_painter.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

namespace {

using drawing::Curve;
using drawing::Pen;
using drawing::SheetGraphics;

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr int kFontPixels = 100; // Large, so that the metrics are exact

QPainterPath PathOf(const Curve& curve, double height) {
    const auto place = [height](const drawing::Vec2& p) { return QPointF(p.u, height - p.v); };
    QPainterPath path;
    if (curve.kind == Curve::Kind::Arc) {
        const QPointF center = place(curve.center);
        const QRectF box(center.x() - curve.radius, center.y() - curve.radius, 2.0 * curve.radius, 2.0 * curve.radius);
        path.arcMoveTo(box, curve.start * kDegrees);
        path.arcTo(box, curve.start * kDegrees, curve.sweep * kDegrees);
        return path;
    }
    path.moveTo(place(curve.points.front()));
    for (const auto& p : curve.points) {
        path.lineTo(place(p));
    }
    return path;
}

} // namespace

void PaintSheet(QPainter& painter, const SheetGraphics& sheet, const SheetLook& look) {
    const auto colorOf = [&look](int owner, const QColor& usual) {
        const QColor other = look.highlight ? look.highlight(owner) : QColor();
        return other.isValid() ? other : usual;
    };
    painter.save();
    for (const auto& stroke : sheet.strokes) {
        const auto& style = drawing::StyleOf(stroke.pen);
        const bool isModel = stroke.pen == Pen::Outline || stroke.pen == Pen::Tangent || stroke.pen == Pen::Hidden ||
                             stroke.pen == Pen::Frame || stroke.owner == 0;
        const double width = std::max(style.width, look.thinnest);
        QPen pen(colorOf(stroke.owner, isModel ? look.lines : look.annotation), width);
        pen.setCapStyle(style.pattern.empty() ? Qt::RoundCap : Qt::FlatCap);
        pen.setJoinStyle(Qt::RoundJoin);
        if (!style.pattern.empty()) {
            QList<qreal> pattern; // In units of the width
            for (const double length : style.pattern) {
                pattern.push_back(length / width);
            }
            pen.setDashPattern(pattern);
        }
        painter.strokePath(PathOf(stroke.curve, sheet.height), pen);
    }
    painter.setPen(Qt::NoPen);
    for (const auto& fill : sheet.fills) {
        QPolygonF shape;
        for (const auto& p : fill.points) {
            shape << QPointF(p.u, sheet.height - p.v);
        }
        painter.setBrush(colorOf(fill.owner, look.annotation));
        painter.drawPolygon(shape);
    }
    for (const auto& label : sheet.labels) {
        QFont font(QStringLiteral("Arial"));
        font.setStyleHint(QFont::SansSerif);
        font.setPixelSize(kFontPixels);
        font.setBold(label.bold);
        const QFontMetricsF metrics(font);
        const QString text = QString::fromStdString(label.text);
        const double scale = label.height / metrics.capHeight();
        const double width = metrics.horizontalAdvance(text);
        painter.save();
        painter.translate(label.at.u, sheet.height - label.at.v);
        painter.rotate(-label.angle * kDegrees);
        painter.scale(scale, scale);
        painter.setFont(font);
        painter.setPen(colorOf(label.owner, label.owner == 0 ? look.lines : look.annotation));
        const double start = label.align == drawing::Align::Left ? 0.0 : label.align == drawing::Align::Center ? -0.5 * width
                                                                                                               : -width;
        painter.drawText(QPointF(start, 0.0), text);
        painter.restore();
    }
    painter.restore();
}

kernel::Result<bool> WriteSheetsPdf(const std::vector<SheetGraphics>& sheets, const QString& file, const QString& title) {
    using Out = kernel::Result<bool>;
    constexpr int kDotsPerInch = 1200;
    // The old file stays as it is until the new one is complete.
    QSaveFile target(file);
    if (!target.open(QIODevice::WriteOnly)) {
        return Out::Failure("The PDF file could not be written: " + target.errorString().toStdString());
    }
    {
        QPdfWriter pdf(&target);
        pdf.setTitle(title);
        pdf.setCreator(QStringLiteral("SPARK3D"));
        pdf.setResolution(kDotsPerInch);
        const auto useSize = [&pdf](const SheetGraphics& sheet) {
            pdf.setPageLayout(QPageLayout(QPageSize(QSizeF(sheet.width, sheet.height), QPageSize::Millimeter, {}, QPageSize::ExactMatch),
                                          QPageLayout::Portrait, QMarginsF()));
        };
        useSize(sheets.front());
        QPainter painter(&pdf);
        for (std::size_t i = 0; i < sheets.size(); ++i) {
            if (i > 0) {
                useSize(sheets[i]);
                pdf.newPage();
            }
            painter.resetTransform();
            painter.scale(kDotsPerInch / 25.4, kDotsPerInch / 25.4);
            PaintSheet(painter, sheets[i], {});
        }
    }
    if (!target.commit()) {
        return Out::Failure("The PDF file could not be written: " + target.errorString().toStdString());
    }
    return Out::Success(true);
}

} // namespace spark3d::ui::desktop
