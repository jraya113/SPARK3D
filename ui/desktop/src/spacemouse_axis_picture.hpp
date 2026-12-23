#pragma once

#include "spacemouse_cap.hpp"

#include <QPolygonF>

namespace spark3d::ui::desktop {

/// A small drawing of the cap with arrows for one movement of kSpaceMouseAxes.
class SpaceMouseAxisPicture final : public QWidget {
public:
    SpaceMouseAxisPicture(int axis, QWidget* parent) : QWidget(parent), axis_(axis) { setFixedSize(52, 38); }

protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& theme = CurrentTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme.text, 1.2));
        painter.setBrush(theme.field);
        const QPointF middle(0.5 * width(), 0.5 * height());
        QPainterPath side;
        side.moveTo(middle + QPointF(-8.0, -4.0));
        side.lineTo(middle + QPointF(-9.5, 5.0));
        side.quadTo(middle + QPointF(0.0, 11.0), middle + QPointF(9.5, 5.0));
        side.lineTo(middle + QPointF(8.0, -4.0));
        painter.drawPath(side);
        painter.drawEllipse(middle + QPointF(0.0, -4.0), 8.0, 3.2);

        painter.setPen(QPen(theme.accent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        // Seen from the front and above, so away from the user is up and to the right.
        const auto arrows = [&painter](const QPolygonF& line) {
            painter.drawPolyline(line);
            Head(painter, line[1], line[0]);
            Head(painter, line[line.size() - 2], line.back());
        };
        const auto arrow = [&painter, &middle](QPointF from, QPointF to) {
            painter.drawLine(middle + from, middle + to);
            Head(painter, middle + from, middle + to);
        };
        const auto arc = [&middle](QPointF center, double wide, double high, double from, double to) {
            QPolygonF line;
            for (int i = 0; i <= 24; ++i) {
                const double angle = (from + (to - from) * i / 24.0) * std::numbers::pi / 180.0;
                line << middle + center + QPointF(wide * std::cos(angle), -high * std::sin(angle));
            }
            return line;
        };
        switch (axis_) {
        case 0:
            arrow({13.0, 1.0}, {22.0, 1.0});
            arrow({-13.0, 1.0}, {-22.0, 1.0});
            break;
        case 1:
            arrow({10.0, -8.0}, {18.0, -15.0});
            arrow({-11.0, 8.0}, {-19.0, 15.0});
            break;
        case 2:
            arrow({0.0, -10.0}, {0.0, -17.5});
            arrow({0.0, 10.5}, {0.0, 17.5});
            break;
        case 3:
            arrows(arc({12.0, -4.0}, 6.0, 12.0, -70.0, 160.0));
            break;
        case 4:
            arrows(arc({0.0, 2.0}, 20.0, 17.0, 25.0, 155.0));
            break;
        default:
            arrows(arc({0.0, 2.0}, 18.0, 11.0, 170.0, 370.0));
            break;
        }
    }

private:
    static void Head(QPainter& painter, const QPointF& from, const QPointF& to) {
        const double angle = std::atan2(to.y() - from.y(), to.x() - from.x());
        for (const double side : {2.5, -2.5}) {
            painter.drawLine(to, to + 4.5 * QPointF(std::cos(angle + side), std::sin(angle + side)));
        }
    }

    int axis_;
};

} // namespace spark3d::ui::desktop
