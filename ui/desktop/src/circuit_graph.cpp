#include "circuit_graph.hpp"

#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

/// A round distance between grid lines that gives about `count` of them.
double RoundStep(double range, int count) {
    const double rough = range / count;
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    const double digit = rough / power;
    return power * (digit < 1.5 ? 1.0 : digit < 3.5 ? 2.0 : digit < 7.5 ? 5.0 : 10.0);
}

struct TimeUnit {
    double factor;
    QString name;
};

TimeUnit UnitFor(double seconds) {
    if (seconds < 1e-3) {
        return {1e6, QStringLiteral("µs")};
    }
    return seconds < 1.0 ? TimeUnit{1e3, QStringLiteral("ms")} : TimeUnit{1.0, QStringLiteral("s")};
}

} // namespace

CircuitGraph::CircuitGraph(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(320, 200);
}

QColor CircuitGraph::LineColor(int number) {
    static constexpr std::array<QRgb, kColors> kPalette{0xff2f7ed8, 0xffd9480f, 0xff2b9348, 0xffb5179e, 0xffc99700, 0xff0f9aa8, 0xff8559d6, 0xffa0522d};
    return QColor(kPalette[static_cast<std::size_t>(number % kColors)]);
}

void CircuitGraph::Show(const std::vector<double>* seconds, std::vector<Line> lines) {
    seconds_ = seconds;
    lines_ = std::move(lines);
    update();
}

void CircuitGraph::SetAxes(Axes axes) {
    axes_ = std::move(axes);
    update();
}

void CircuitGraph::SetMarker(std::optional<double> at) {
    marker_ = at;
    update();
}

QRectF CircuitGraph::PlotArea() const {
    const auto text = fontMetrics();
    return QRectF(rect()).adjusted(text.horizontalAdvance(QStringLiteral("-000.00 ")) + 6, text.height(), -text.height(), -2.2 * text.height());
}

void CircuitGraph::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), palette().base());
    const QRectF area = PlotArea();
    painter.setPen(palette().color(QPalette::Text));
    if (!seconds_ || seconds_->size() < 2 || lines_.empty()) {
        if (axes_) {
            painter.drawText(rect(), Qt::AlignCenter, axes_->empty);
            return;
        }
        painter.drawText(rect(), Qt::AlignCenter, seconds_ ? tr("Check a connection to see its voltage.") : tr("Click Simulate to see the voltages."));
        return;
    }

    const bool fromZero = !axes_ || axes_->fromZero;
    double low = fromZero ? 0.0 : lines_.front().volts->front();
    double high = low;
    for (const auto& line : lines_) {
        const auto [least, most] = std::ranges::minmax(*line.volts);
        low = std::min(low, least);
        high = std::max(high, most);
    }
    if (high - low < 1e-9) {
        high = low + 1.0;
    }
    const double margin = 0.05 * (high - low);
    high += margin;
    low -= low < 0.0 || !fromZero ? margin : 0.0;
    const double start = axes_ ? seconds_->front() : 0.0;
    const double end = seconds_->back();
    const auto x = [&](double seconds) { return area.left() + area.width() * (seconds - start) / (end - start); };
    const auto y = [&](double volts) { return area.bottom() - area.height() * (volts - low) / (high - low); };

    const QLocale locale;
    const auto unit = axes_ ? TimeUnit{1.0, axes_->acrossUnit} : UnitFor(end);
    QColor grid = palette().color(QPalette::Text);
    grid.setAlphaF(0.18F);
    const int textHeight = fontMetrics().height();
    const auto decimals = [](double step) { return std::max(0, static_cast<int>(-std::floor(std::log10(step) + 1e-9))); };
    const double voltStep = RoundStep(high - low, 6);
    for (double v = std::ceil(low / voltStep) * voltStep; v <= high; v += voltStep) {
        painter.setPen(grid);
        painter.drawLine(QPointF(area.left(), y(v)), QPointF(area.right(), y(v)));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QRectF(0, y(v) - textHeight, area.left() - 6, 2 * textHeight), Qt::AlignRight | Qt::AlignVCenter,
                         locale.toString(std::abs(v) < voltStep / 1e3 ? 0.0 : v, 'f', decimals(voltStep)));
    }
    const double timeStep = RoundStep((end - start) * unit.factor, 6);
    for (double t = std::ceil(start * unit.factor / timeStep - 1.0e-9) * timeStep; t <= end * unit.factor * 1.0001; t += timeStep) {
        const double at = x(t / unit.factor);
        painter.setPen(grid);
        painter.drawLine(QPointF(at, area.top()), QPointF(at, area.bottom()));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(QRectF(at - 60, area.bottom() + 2, 120, textHeight), Qt::AlignHCenter, locale.toString(t, 'f', decimals(timeStep)));
    }
    painter.drawText(QRectF(area.left(), area.bottom() + 2 + textHeight, area.width(), textHeight), Qt::AlignHCenter, axes_ ? axes_->across : tr("Time in %1").arg(unit.name));
    painter.drawText(QRectF(4, 0, area.width(), textHeight), Qt::AlignLeft, axes_ ? axes_->up : tr("Volts"));
    if (axes_ && lines_.size() > 1) {
        double right = area.right();
        for (auto line = lines_.rbegin(); line != lines_.rend(); ++line) {
            const int width = fontMetrics().horizontalAdvance(line->name);
            painter.setPen(line->color);
            painter.drawText(QRectF(right - width, 0, width + 1, textHeight), Qt::AlignLeft, line->name);
            right -= width + 16;
        }
    }

    painter.setRenderHint(QPainter::Antialiasing);
    painter.save();
    painter.setClipRect(area.adjusted(-1, -1, 1, 1));
    for (const auto& line : lines_) {
        QPolygonF points;
        for (std::size_t i = 0; i < seconds_->size(); ++i) {
            points << QPointF(x((*seconds_)[i]), y((*line.volts)[i]));
        }
        painter.setPen(QPen(line.color, 1.8));
        painter.drawPolyline(points);
    }
    painter.restore();
    if (marker_ && *marker_ >= start && *marker_ <= end) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 1.5));
        painter.drawLine(QPointF(x(*marker_), area.top()), QPointF(x(*marker_), area.bottom()));
    }

    if (!pointer_ || *pointer_ < area.left() || *pointer_ > area.right()) {
        return;
    }
    const double at = start + (*pointer_ - area.left()) / area.width() * (end - start);
    const auto next = std::ranges::lower_bound(*seconds_, at);
    const auto index = static_cast<std::size_t>(std::min(next - seconds_->begin(), static_cast<std::ptrdiff_t>(seconds_->size()) - 1));
    painter.setPen(palette().color(QPalette::Text));
    painter.drawLine(QPointF(*pointer_, area.top()), QPointF(*pointer_, area.bottom()));
    QStringList texts{locale.toString(at * unit.factor, 'g', 4) + QLatin1Char(' ') + unit.name};
    int width = fontMetrics().horizontalAdvance(texts.front());
    for (const auto& line : lines_) {
        texts << line.name + QStringLiteral(": ") + locale.toString((*line.volts)[index], 'f', axes_ ? axes_->decimals : 3) + QLatin1Char(' ') +
                     (axes_ ? axes_->upUnit : QStringLiteral("V"));
        width = std::max(width, fontMetrics().horizontalAdvance(texts.back()));
    }
    QRectF box(*pointer_ + 10, area.top() + 6, width + 16, textHeight * static_cast<double>(texts.size()) + 10);
    if (box.right() > area.right()) {
        box.moveRight(*pointer_ - 10);
    }
    painter.setBrush(palette().color(QPalette::ToolTipBase));
    painter.drawRect(box);
    for (int i = 0; i < texts.size(); ++i) {
        painter.setPen(i == 0 ? palette().color(QPalette::ToolTipText) : lines_[static_cast<std::size_t>(i - 1)].color);
        painter.drawText(QPointF(box.left() + 8, box.top() + 5 + fontMetrics().ascent() + i * textHeight), texts[i]);
    }
}

void CircuitGraph::mouseMoveEvent(QMouseEvent* event) {
    pointer_ = event->position().x();
    update();
}

void CircuitGraph::leaveEvent(QEvent*) {
    pointer_.reset();
    update();
}

} // namespace spark3d::ui::desktop
