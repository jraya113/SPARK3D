#pragma once

#include "spacemouse_axes.hpp"
#include "theme.hpp"

#include <QPainter>
#include <QPainterPath>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

[[nodiscard]] inline QColor MixedColor(const QColor& a, const QColor& b, double share) {
    return QColor::fromRgbF(static_cast<float>(a.redF() + share * (b.redF() - a.redF())),
                            static_cast<float>(a.greenF() + share * (b.greenF() - a.greenF())),
                            static_cast<float>(a.blueF() + share * (b.blueF() - a.blueF())));
}

/// A picture of the cap on its base, held the way the user holds the real one.
class SpaceMouseCap final : public QWidget {
public:
    explicit SpaceMouseCap(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("spaceMouseCap"));
    }

    void Show(const SpaceMousePacket& held) {
        held_ = held;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& theme = CurrentTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        const QColor metal = MixedColor(theme.faintText, theme.canvasBottom, 0.35);
        painter.setPen(QPen(theme.border, 1.0));
        painter.setBrush(metal);
        const auto baseTop = Ring(1.35, -0.75, false);
        painter.drawPath(Hull(baseTop, Ring(1.45, -1.05, false)));
        painter.setBrush(metal.lighter(112));
        painter.drawPolygon(baseTop);

        painter.setBrush(MixedColor(theme.text, metal, 0.35));
        const auto top = Ring(0.92, 0.35, true);
        painter.drawPath(Hull(Ring(1.0, 0.2, true), Ring(1.0, -0.45, true)));
        painter.drawPath(Hull(top, Ring(1.0, 0.2, true)));
        painter.setBrush(MixedColor(theme.text, metal, 0.6));
        painter.drawPolygon(top);

        // Where the cap rests, and a line on it that makes a twist visible.
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(theme.accent, 1.5, Qt::DashLine));
        painter.drawPolygon(Ring(0.92, 0.35, false));
        painter.setPen(QPen(theme.accent, 4.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(Place({0.0, 0.2, 0.35}, true), Place({0.0, 0.8, 0.35}, true));
    }

private:
    /// Where a point of the cap is seen. x is right, y away from the user and z up.
    [[nodiscard]] QPointF Place(kernel::Vec3 at, bool held) const {
        if (held) {
            const auto part = [](int16_t raw) { return std::clamp(raw / static_cast<double>(kSpaceMouseFullScale), -1.0, 1.0); };
            // The device counts towards the user and down, with turns by the right-hand rule.
            const auto turned = [](double& a, double& b, double angle) {
                const double c = std::cos(angle);
                const double s = std::sin(angle);
                const double before = a;
                a = c * a - s * b;
                b = s * before + c * b;
            };
            turned(at.x, at.y, -0.7 * part(held_.rz));
            turned(at.y, at.z, 0.4 * part(held_.rx));
            turned(at.z, at.x, -0.4 * part(held_.ry));
            at.x += 0.4 * part(held_.tx);
            at.y -= 0.4 * part(held_.ty);
            at.z -= 0.35 * part(held_.tz);
        }
        const double scale = std::min(width() / 3.4, height() / 3.3);
        constexpr double kFromAbove = 0.6; // Sine of the angle that the user looks down at
        return {0.5 * width() + scale * at.x, 0.46 * height() - scale * (kFromAbove * at.y + 0.8 * at.z)};
    }

    [[nodiscard]] QPolygonF Ring(double radius, double z, bool held) const {
        QPolygonF ring;
        for (int i = 0; i < 64; ++i) {
            const double angle = 2.0 * std::numbers::pi * i / 64.0;
            ring << Place({radius * std::cos(angle), radius * std::sin(angle), z}, held);
        }
        return ring;
    }

    /// The outline of a short piece of a cone between two rings.
    [[nodiscard]] static QPainterPath Hull(const QPolygonF& a, const QPolygonF& b) {
        QPainterPath path;
        path.addPolygon(a);
        path.closeSubpath();
        QPainterPath all = path;
        QPainterPath other;
        other.addPolygon(b);
        other.closeSubpath();
        all = all.united(other);
        for (qsizetype i = 0; i < a.size(); ++i) {
            const qsizetype next = (i + 1) % a.size();
            QPainterPath side;
            side.addPolygon(QPolygonF{a[i], a[next], b[next], b[i]});
            side.closeSubpath();
            all = all.united(side);
        }
        return all.simplified();
    }

    SpaceMousePacket held_;
};

} // namespace spark3d::ui::desktop
