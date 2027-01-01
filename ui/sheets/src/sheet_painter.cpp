#include "spark3d/ui/sheets/sheet_painter.hpp"

#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QImage>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>

namespace spark3d::ui::sheets {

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

/// The color of the style, or the usual one.
QColor OwnColor(const drawing::LineLook& style, const QColor& usual) {
    return style.color ? QColor(style.color->red, style.color->green, style.color->blue) : usual;
}

/// The picture in a file. The last ones are kept, because a sheet is painted at every move of the mouse.
QImage ImageOf(const std::shared_ptr<const std::string>& file) {
    struct Known {
        std::weak_ptr<const std::string> file;
        QImage image;
    };
    static std::vector<Known> known;
    std::erase_if(known, [](const Known& each) { return each.file.expired(); });
    for (const auto& each : known) {
        if (each.file.lock() == file) {
            return each.image;
        }
    }
    const QByteArray bytes = file ? QByteArray::fromBase64(QByteArray::fromStdString(*file)) : QByteArray();
    known.push_back({file, QImage::fromData(bytes)});
    return known.back().image;
}

} // namespace

void PaintSheet(QPainter& painter, const SheetGraphics& sheet, const SheetLook& look) {
    const auto colorOf = [&look](int owner, const QColor& usual) {
        const QColor other = look.highlight ? look.highlight(owner) : QColor();
        return other.isValid() ? other : usual;
    };
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const auto& picture : sheet.pictures) {
        const QRectF place(QPointF(picture.low.u, sheet.height - picture.high.v), QPointF(picture.high.u, sheet.height - picture.low.v));
        if (picture.pixels) {
            const auto& pixels = *picture.pixels;
            painter.drawImage(place, QImage(pixels.pixels.data(), pixels.width, pixels.height, 4 * pixels.width, QImage::Format_RGBA8888));
        } else if (const QImage image = ImageOf(picture.file); !image.isNull()) {
            painter.drawImage(place, image);
        } else {
            painter.setPen(QPen(look.annotation, 0.25));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(place); // The picture is damaged, but its place shows that there is one.
            painter.drawLine(place.topLeft(), place.bottomRight());
        }
        if (const QColor color = colorOf(picture.owner, QColor()); picture.file && color.isValid()) {
            painter.setPen(QPen(color, 0.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(place);
        }
    }
    for (const auto& stroke : sheet.strokes) {
        const auto style = drawing::LookOf(sheet.styles, stroke.pen, stroke.layer);
        const bool isModel = stroke.pen == Pen::Outline || stroke.pen == Pen::Tangent || stroke.pen == Pen::Hidden ||
                             stroke.pen == Pen::Frame || stroke.pen == Pen::Phantom || stroke.owner == 0;
        const double width = std::max(style.width, look.thinnest);
        QPen pen(colorOf(stroke.owner, OwnColor(style, isModel ? look.lines : look.annotation)), width);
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
        painter.setBrush(colorOf(fill.owner, OwnColor(drawing::LookOf(sheet.styles, Pen::Thin, fill.layer), look.annotation)));
        painter.drawPolygon(shape);
    }
    for (const auto& label : sheet.labels) {
        QFont font(label.font.empty() ? QStringLiteral("Arial") : QString::fromStdString(label.font));
        font.setStyleHint(QFont::SansSerif);
#ifdef Q_OS_ANDROID
        // Android has no Arial, and Qt may then take letters and digits from two different fonts.
        font.setFamilies(font.families() << QFontDatabase::systemFont(QFontDatabase::GeneralFont).family());
#endif
        font.setPixelSize(kFontPixels);
        font.setBold(label.bold);
        font.setItalic(label.italic);
        const QFontMetricsF metrics(font);
        const QString text = QString::fromStdString(label.text);
        const double scale = label.height / metrics.capHeight();
        const double width = metrics.horizontalAdvance(text);
        painter.save();
        painter.translate(label.at.u, sheet.height - label.at.v);
        painter.rotate(-label.angle * kDegrees);
        // The room for a text is that of Arial. A wider font is made narrower, so that it stays within the lines around it.
        const double room = label.font.empty() ? width : drawing::TextWidth(label.text, label.height, label.bold) / scale;
        painter.scale(width > room ? scale * room / width : scale, scale);
        painter.setFont(font);
        painter.setPen(colorOf(label.owner, OwnColor(drawing::LookOf(sheet.styles, Pen::Text, label.layer), label.owner == 0 ? look.lines : look.annotation)));
        const double start = label.align == drawing::Align::Left ? 0.0 : label.align == drawing::Align::Center ? -0.5 * width
                                                                                                               : -width;
        painter.drawText(QPointF(start, 0.0), text);
        painter.restore();
    }
    painter.restore();
}

QTransform OnPaper(const SheetGraphics& sheet, const QRectF& paper, const QRectF& printable) {
    constexpr double kTolerance = 0.5; // Printers round the sizes of paper.
    const bool fits = sheet.width <= paper.width() + kTolerance && sheet.height <= paper.height() + kTolerance;
    const QRectF room = fits ? paper : printable;
    const double scale = fits ? 1.0 : std::min(room.width() / sheet.width, room.height() / sheet.height);
    QTransform place;
    place.translate(room.center().x() - 0.5 * scale * sheet.width, room.center().y() - 0.5 * scale * sheet.height);
    place.scale(scale, scale);
    return place;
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
        pdf.setCreator(QStringLiteral("Spark Designer"));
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

} // namespace spark3d::ui::sheets
