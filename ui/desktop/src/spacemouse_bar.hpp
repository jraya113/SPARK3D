#pragma once

#include "spacemouse_axes.hpp"
#include "theme.hpp"

#include <QPainter>
#include <QWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

/// Shows how far the cap is moved: to the right of the middle for one way, to the left for the other.
class SpaceMouseBar final : public QWidget {
public:
    explicit SpaceMouseBar(QWidget* parent) : QWidget(parent) {
        setMinimumSize(140, fontMetrics().height() + 6);
    }

    void SetValue(int value) {
        if (value != value_) {
            value_ = value;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& theme = CurrentTheme();
        QPainter painter(this);
        const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        painter.fillRect(frame, theme.field);
        const double middle = frame.center().x();
        const double share = std::clamp(value_ / static_cast<double>(kSpaceMouseFullScale), -1.0, 1.0);
        const double end = middle + share * 0.5 * frame.width();
        painter.fillRect(QRectF(QPointF(std::min(middle, end), frame.top()), QPointF(std::max(middle, end), frame.bottom())),
                         theme.accent);
        painter.setPen(theme.border);
        painter.drawRect(frame);
        painter.drawLine(QPointF(middle, frame.top()), QPointF(middle, frame.bottom()));
        // The number stands on the empty side.
        painter.setPen(theme.text);
        const QRectF left(frame.left(), frame.top(), middle - frame.left() - 6.0, frame.height());
        const QRectF right(middle + 6.0, frame.top(), frame.right() - middle - 6.0, frame.height());
        painter.drawText(value_ > 0 ? left : right, Qt::AlignVCenter | (value_ > 0 ? Qt::AlignRight : Qt::AlignLeft),
                         QString::number(value_));
    }

private:
    int value_ = 0;
};

} // namespace spark3d::ui::desktop
