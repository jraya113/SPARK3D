#include "relation_marks.hpp"

#include "ribbon_builder.hpp"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;

namespace {

constexpr int kButton = 26;
constexpr double kArrow = 9.0; // Pixels

Vec3 Plus(const Vec3& a, const Vec3& b, double by) {
    return {a.x + b.x * by, a.y + b.y * by, a.z + b.z * by};
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

} // namespace

/// Lies over the whole view and lets the mouse through.
class RelationMarks::Arrows final : public QWidget {
public:
    Arrows(const PixelOf& pixelOf, QWidget* host) : QWidget(host), pixelOf_(pixelOf) {
        setObjectName(QStringLiteral("freedomArrows"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

    std::vector<Freedom> parts;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        for (const auto& part : parts) {
            for (const auto& slide : part.motions.slides) {
                DrawLine(painter, {part.middle, Plus(part.middle, slide, 0.7 * part.size)}, QColor(20, 90, 200));
            }
            for (const auto& turn : part.motions.turns) {
                DrawTurn(painter, turn, part.size);
            }
        }
    }

private:
    void DrawTurn(QPainter& painter, const assembly::FreeMotions::Turn& turn, double size) const {
        const Vec3& axis = turn.axis;
        Vec3 side = Cross(axis, std::abs(axis.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0});
        const double length = std::sqrt(side.x * side.x + side.y * side.y + side.z * side.z);
        side = {side.x / length, side.y / length, side.z / length};
        const Vec3 up = Cross(axis, side);
        // Around the end of the axis, so that three of them do not lie on each other
        const Vec3 center = Plus(turn.point, axis, 0.5 * size);
        std::vector<Vec3> arc;
        for (int i = 0; i <= 20; ++i) {
            const double angle = (30.0 + 15.0 * i) * std::numbers::pi / 180.0;
            arc.push_back(Plus(Plus(center, side, 0.16 * size * std::cos(angle)), up, 0.16 * size * std::sin(angle)));
        }
        const QColor color(200, 90, 0);
        DrawLine(painter, arc, color);
        DrawLine(painter, {turn.point, center}, color, false);
    }

    void DrawLine(QPainter& painter, const std::vector<Vec3>& points, const QColor& color, bool arrow = true) const {
        QPolygonF line;
        for (const auto& point : points) {
            const auto pixel = pixelOf_(point);
            if (!pixel) {
                return;
            }
            line << *pixel;
        }
        QPolygonF head;
        const QPointF end = line.last();
        const QPointF way = end - line[line.size() - 2];
        if (const double length = std::hypot(way.x(), way.y()); arrow && length > 1.0e-3) {
            const QPointF along = way / length;
            const QPointF across(-along.y(), along.x());
            head << end + along * kArrow << end + across * (0.5 * kArrow) << end - across * (0.5 * kArrow);
        }
        for (const auto& [paint, width] : {std::pair{QColor(255, 255, 255, 190), 5.0}, std::pair{color, 2.4}}) {
            painter.setPen(QPen(paint, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawPolyline(line);
            painter.setBrush(paint);
            painter.setPen(QPen(paint, width - 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolygon(head);
        }
    }

    const PixelOf& pixelOf_;
};

RelationMarks::RelationMarks(PixelOf pixelOf, QWidget* host) : QObject(host), pixelOf_(std::move(pixelOf)), host_(host) {}

void RelationMarks::Show(std::vector<Mark> marks) {
    for (auto* button : std::exchange(buttons_, {})) {
        button->hide();
        button->deleteLater(); // It may have been clicked just now.
    }
    marks_ = std::move(marks);
    for (const auto& mark : marks_) {
        auto* button = new QToolButton(host_);
        button->setObjectName(QStringLiteral("relationMark"));
        button->setProperty("featureId", mark.featureId);
        button->setProperty("broken", !mark.error.isEmpty());
        button->setToolTip(mark.error.isEmpty() ? mark.name : mark.name + QStringLiteral("\n") + mark.error);
        button->setFixedSize(kButton, kButton);
        button->setFocusPolicy(Qt::NoFocus);
        SetThemedIcon(button, mark.icon, 18);
        button->installEventFilter(this);
        buttons_.push_back(button);
    }
    Place();
}

void RelationMarks::ShowFreedom(std::vector<Freedom> parts) {
    if (parts.empty()) {
        if (arrows_) {
            arrows_->hide();
        }
        return;
    }
    if (!arrows_) {
        arrows_ = new Arrows(pixelOf_, host_);
    }
    arrows_->parts = std::move(parts);
    Place();
    arrows_->show();
}

void RelationMarks::Place() {
    if (arrows_) {
        arrows_->setGeometry(host_->rect());
        arrows_->update();
    }
    std::vector<QPoint> taken;
    for (std::size_t i = 0; i < buttons_.size(); ++i) {
        const auto pixel = pixelOf_(marks_[i].at);
        buttons_[i]->setVisible(pixel && host_->rect().contains(pixel->toPoint()));
        if (!pixel) {
            continue;
        }
        QPoint at = pixel->toPoint() - QPoint(kButton / 2, kButton / 2);
        const auto overlaps = [&](const QPoint& other) {
            return std::abs(other.x() - at.x()) < kButton && std::abs(other.y() - at.y()) < kButton;
        };
        // Beside the others at the same place
        for (auto other = taken.begin(); other != taken.end();) {
            if (overlaps(*other)) {
                at.setX(other->x() + kButton + 1);
                other = taken.begin();
            } else {
                ++other;
            }
        }
        taken.push_back(at);
        buttons_[i]->move(at);
        buttons_[i]->raise();
    }
}

bool RelationMarks::eventFilter(QObject* watched, QEvent* event) {
    const QString feature = watched->property("featureId").toString();
    if (event->type() == QEvent::MouseButtonDblClick) {
        emit Activated(feature);
        return true;
    }
    if (event->type() == QEvent::MouseButtonPress) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            emit Clicked(feature);
        } else if (mouse->button() == Qt::RightButton) {
            emit MenuWanted(feature, mouse->globalPosition().toPoint());
        }
        return mouse->button() == Qt::RightButton;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
