#include "stack_up_chart.hpp"

#include <QColor>
#include <QFontMetrics>
#include <QPainter>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

StackUpChart::StackUpChart(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("stackUpChart"));
    setFixedHeight(150);
}

void StackUpChart::Show(mbd::StackResult result, std::optional<double> lowest, std::optional<double> highest, document::LengthUnit unit) {
    unit_ = unit;
    result_ = std::move(result);
    lowest_ = lowest;
    highest_ = highest;
    update();
}

void StackUpChart::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette().base());
    if (result_.histogram.empty()) {
        return;
    }
    const QColor good(0x2f, 0x7e, 0xd8);
    const QColor bad(0xd9, 0x3a, 0x2b);
    const QColor text = palette().color(QPalette::Text);
    const int line = fontMetrics().height();
    double low = std::min(result_.lowest, result_.histogramFrom);
    double high = std::max(result_.highest, result_.histogramTo);
    low = std::min(low, lowest_.value_or(low));
    high = std::max(high, highest_.value_or(high));
    const double margin = 0.06 * (high - low);
    low -= margin;
    high += margin;
    const QRectF area = QRectF(rect()).adjusted(6, line + 4, -6, -2.0 * line - 6);
    const auto x = [&](double value) { return area.left() + area.width() * (value - low) / (high - low); };

    const double most = *std::max_element(result_.histogram.begin(), result_.histogram.end());
    const double step = (result_.histogramTo - result_.histogramFrom) / static_cast<double>(result_.histogram.size());
    double from = result_.histogramFrom;
    for (const int count : result_.histogram) {
        const double middle = from + 0.5 * step;
        const bool isOut = (lowest_ && middle < *lowest_) || (highest_ && middle > *highest_);
        const double height = area.height() * count / most;
        painter.fillRect(QRectF(x(from), area.bottom() - height, std::max(1.0, x(from + step) - x(from) - 1.0), height), isOut ? bad : good);
        from += step;
    }
    painter.setPen(text);
    painter.drawLine(area.bottomLeft(), area.bottomRight());

    // The worst case, as a line below the bars with an end at each side
    const double below = area.bottom() + 5.0;
    painter.setPen(QPen(text, 1.5));
    painter.drawLine(QPointF(x(result_.lowest), below), QPointF(x(result_.highest), below));
    for (const double end : {result_.lowest, result_.highest}) {
        painter.drawLine(QPointF(x(end), below - 3.0), QPointF(x(end), below + 3.0));
    }
    const auto write = [&](double at, double top, const QString& what) {
        const double width = fontMetrics().horizontalAdvance(what) + 2.0;
        const double left = std::clamp(x(at) - 0.5 * width, 0.0, std::max(0.0, this->width() - width));
        painter.drawText(QRectF(left, top, width, line), Qt::AlignCenter, what);
    };
    const auto number = [this](double value) {
        return QString::number(value / document::MillimetersIn(unit_), 'f', unit_ == document::LengthUnit::Inch ? 4 : 3);
    };
    write(result_.lowest, below + 4.0, number(result_.lowest));
    write(result_.highest, below + 4.0, number(result_.highest));

    painter.setPen(QPen(bad, 1.5, Qt::DashLine));
    for (const auto& limit : {lowest_, highest_}) {
        if (limit) {
            painter.drawLine(QPointF(x(*limit), area.top()), QPointF(x(*limit), area.bottom()));
        }
    }
    painter.setPen(bad);
    for (const auto& limit : {lowest_, highest_}) {
        if (limit) {
            write(*limit, 2.0, number(*limit));
        }
    }
}

} // namespace spark3d::ui::desktop
