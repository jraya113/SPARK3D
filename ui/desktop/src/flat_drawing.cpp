#include "flat_drawing.hpp"

#include "spark3d/kernel/sketch_profile.hpp"
#include "theme.hpp"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr double kMargin = 8.0;

QPainterPath PathOf(const std::vector<kernel::ProfileCurve>& curves) {
    QPainterPath path;
    for (const auto& curve : curves) {
        const auto points = kernel::SampleCurve(curve);
        for (std::size_t i = 0; i < points.size(); ++i) {
            const QPointF at(points[i].u, points[i].v);
            i == 0 ? path.moveTo(at) : path.lineTo(at);
        }
    }
    return path;
}

double DistanceTo(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF along = b - a;
    const double size = QPointF::dotProduct(along, along);
    const double part = size > 0.0 ? std::clamp(QPointF::dotProduct(p - a, along) / size, 0.0, 1.0) : 0.0;
    const QPointF off = p - a - along * part;
    return std::hypot(off.x(), off.y());
}

} // namespace

FlatDrawing::FlatDrawing(const sheetmetal::FlatPattern& pattern, QWidget* parent)
    : QWidget(parent), pattern_(pattern), outline_(PathOf(pattern.outline)), forms_(PathOf(pattern.forms)) {
    setObjectName(QStringLiteral("flatDrawing"));
    setAccessibleName(tr("The flat pattern"));
    setToolTip(tr("The flat sheet. Click the line of a bend to see its values"));
    setFixedHeight(sizeHint().height());
}

void FlatDrawing::Highlight(int bend) {
    highlighted_ = bend;
    update();
}

QSize FlatDrawing::sizeHint() const {
    constexpr int kWidth = 260;
    const double tall = pattern_.lengthMm > 0.0 ? kWidth * pattern_.widthMm / pattern_.lengthMm : kWidth;
    return {kWidth, std::clamp(static_cast<int>(tall + 2.0 * kMargin), 60, 180)};
}

QTransform FlatDrawing::Fit() const {
    const double scale = std::min((width() - 2.0 * kMargin) / std::max(pattern_.lengthMm, 1.0e-6),
                                  (height() - 2.0 * kMargin) / std::max(pattern_.widthMm, 1.0e-6));
    QTransform fit;
    fit.translate(0.5 * width(), 0.5 * height());
    fit.scale(scale, -scale); // The Y axis of the sheet points up.
    fit.translate(-0.5 * pattern_.lengthMm, -0.5 * pattern_.widthMm);
    return fit;
}

void FlatDrawing::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto fit = Fit();
    painter.setPen(QPen(palette().color(QPalette::WindowText), 1.2));
    painter.drawPath(fit.map(outline_));
    painter.setPen(QPen(palette().color(QPalette::Disabled, QPalette::WindowText), 1.0));
    painter.drawPath(fit.map(forms_));
    for (std::size_t i = 0; i < pattern_.bends.size(); ++i) {
        const auto& bend = pattern_.bends[i];
        QPen pen(bend.up ? CurrentTheme().accent : CurrentTheme().error, static_cast<int>(i) == highlighted_ ? 3.0 : 1.2);
        pen.setStyle(bend.isMark ? Qt::DashDotLine : Qt::DashLine);
        painter.setPen(pen);
        for (const auto& [a, b] : bend.lines) {
            painter.drawLine(fit.map(QPointF(a.u, a.v)), fit.map(QPointF(b.u, b.v)));
        }
    }
}

void FlatDrawing::mousePressEvent(QMouseEvent* event) {
    constexpr double kReach = 8.0; // Pixels
    const auto fit = Fit();
    int best = -1;
    double nearest = kReach;
    for (std::size_t i = 0; i < pattern_.bends.size(); ++i) {
        for (const auto& [a, b] : pattern_.bends[i].lines) {
            const double here = DistanceTo(event->position(), fit.map(QPointF(a.u, a.v)), fit.map(QPointF(b.u, b.v)));
            if (here < nearest) {
                nearest = here;
                best = static_cast<int>(i);
            }
        }
    }
    if (best >= 0) {
        emit Picked(best);
    }
}

} // namespace spark3d::ui::desktop
