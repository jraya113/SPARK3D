// How Base View puts views on the sheet: the base view can be dragged and turned, and every click
// beside it adds a view from that side.
#include "drawing_canvas.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Frame;
using drawing::StandardView;
using drawing::View;
using kernel::Vec2;
using kernel::Vec3;

namespace {

constexpr double kFrame = 10.0; // Pixels between a view and the frame around it
const QColor kGreen(0x1f, 0xa8, 0x3c);

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Minus(const Vec3& a) { return {-a.x, -a.y, -a.z}; }

struct Side {
    StandardView view;
    const char* name;
};
constexpr std::array kFaces{Side{StandardView::Front, QT_TRANSLATE_NOOP("DrawingCanvas", "FRONT")},
                            Side{StandardView::Back, QT_TRANSLATE_NOOP("DrawingCanvas", "BACK")},
                            Side{StandardView::Left, QT_TRANSLATE_NOOP("DrawingCanvas", "LEFT")},
                            Side{StandardView::Right, QT_TRANSLATE_NOOP("DrawingCanvas", "RIGHT")},
                            Side{StandardView::Top, QT_TRANSLATE_NOOP("DrawingCanvas", "TOP")},
                            Side{StandardView::Bottom, QT_TRANSLATE_NOOP("DrawingCanvas", "BOTTOM")}};

enum CubePart { kLeft, kRight, kAbove, kBelow, kClockwise, kCounterclockwise, kCorner };

} // namespace

void DrawingCanvas::StartPlacing(int view, const Vec2& center) {
    SetTool(Tool::Select);
    selected_ = 0;
    hovered_ = 0;
    placing_ = Placing{view, center, {}, {}};
    held_ = -1;
    setCursor(Qt::ArrowCursor);
}

void DrawingCanvas::StopPlacing() {
    placing_.reset();
    held_ = -1;
    preview_.reset();
    setCursor(Qt::ArrowCursor);
    Compose();
}

const View* DrawingCanvas::BaseOfPlacing() const {
    if (!placing_ || !preview_) {
        return nullptr;
    }
    return drawing::FindView(std::as_const(preview_->sheets[static_cast<std::size_t>(sheet_)]), placing_->view);
}

QRectF DrawingCanvas::FrameAround(const View& view) const {
    const auto& sheet = preview_ ? preview_->sheets[static_cast<std::size_t>(sheet_)] : CurrentSheet();
    const auto geometry = model_->Geometry(sheet, view);
    return QRectF(ToScreen(drawing::ToSheet(view, geometry->low)), ToScreen(drawing::ToSheet(view, geometry->high)))
        .normalized()
        .adjusted(-kFrame, -kFrame, kFrame, kFrame);
}

std::vector<QRectF> DrawingCanvas::FramesOfPlacing() const {
    std::vector<QRectF> frames;
    if (const View* base = BaseOfPlacing()) {
        frames.push_back(FrameAround(*base));
        // The views that the command adds come last, in the order of the clicks.
        const auto& views = preview_->sheets[static_cast<std::size_t>(sheet_)].views;
        const std::size_t shown = placing_->others.size() + (placing_->next ? 1U : 0U);
        for (std::size_t i = views.size() - std::min(shown, views.size() - 1U); i < views.size(); ++i) {
            frames.push_back(FrameAround(views[i]));
        }
    }
    return frames;
}

std::vector<std::pair<int, QRectF>> DrawingCanvas::CubeOfPlacing() const {
    const View* base = BaseOfPlacing();
    if (!base) {
        return {};
    }
    const double size = byTouch_ ? 64.0 : 42.0;
    const double arrow = byTouch_ ? 36.0 : 18.0;
    const QRectF frame = FrameAround(*base);
    const double around = size / 2.0 + arrow + 6.0;
    // The panel of the command is at the right on the tablet, and at the left on the desktop.
    QPointF middle = byTouch_ ? frame.topLeft() - QPointF(around, around) : frame.topRight() + QPointF(around, -around);
    middle.setX(std::clamp(middle.x(), around, std::max(around, width() - around)));
    middle.setY(std::clamp(middle.y(), around, std::max(around, height() - around)));
    const auto at = [&](double x, double y, double wide) {
        return QRectF(middle + QPointF(x, y) - QPointF(wide / 2.0, wide / 2.0), QSizeF(wide, wide));
    };
    const double off = (size + arrow) / 2.0 + 2.0;
    std::vector<std::pair<int, QRectF>> parts{{kCorner, at(0, 0, size)}, {kLeft, at(-off, 0, arrow)}, {kRight, at(off, 0, arrow)}};
    if (!base->pictorial) {
        parts.insert(parts.end(), {{kAbove, at(0, -off, arrow)}, {kBelow, at(0, off, arrow)},
                                   {kCounterclockwise, at(-off, -off, arrow)}, {kClockwise, at(off, -off, arrow)}});
    }
    return parts;
}

void DrawingCanvas::TurnBase(int part) {
    const View* base = BaseOfPlacing();
    if (!base) {
        return;
    }
    Frame next = base->frame;
    const Vec3 toward = drawing::TowardViewer(next);
    bool pictorial = base->pictorial;
    if (part == kCorner) {
        pictorial = !pictorial;
        next = drawing::FrameOf(pictorial ? StandardView::Isometric : StandardView::Front);
    } else if (pictorial) { // To the corner beside this one, with the same side up
        const double way = part == kLeft ? -1.0 : 1.0;
        const auto turned = [way](const Vec3& v) { return Vec3{-way * v.y, way * v.x, v.z}; };
        next = {turned(next.right), turned(next.up)};
    } else {
        switch (part) {
        case kLeft: next.right = toward; break;
        case kRight: next.right = Minus(toward); break;
        case kAbove: next.up = Minus(toward); break;
        case kBelow: next.up = toward; break;
        case kClockwise: next = {next.up, Minus(next.right)}; break;
        default: next = {Minus(next.up), next.right}; break;
        }
    }
    placing_->next.reset();
    emit BaseTurned(next, pictorial);
}

std::optional<DrawingCanvas::Placing::Other> DrawingCanvas::NextOfPlacing(const QPointF& position) const {
    const View* base = BaseOfPlacing();
    if (!base || base->pictorial) {
        return std::nullopt; // Nothing is in line with an isometric view.
    }
    const auto frames = FramesOfPlacing();
    const std::size_t placed = std::min(frames.size(), 1U + placing_->others.size());
    if (std::any_of(frames.begin(), frames.begin() + static_cast<std::ptrdiff_t>(placed), [&](const QRectF& frame) { return frame.contains(position); })) {
        return std::nullopt;
    }
    if (!QRectF(ToScreen({0.0, graphics_.height}), ToScreen({graphics_.width, 0.0})).contains(position)) {
        return std::nullopt;
    }
    const Vec2 at = FromScreen(position);
    const auto placement = drawing::PlacementTowards(placing_->base, at);
    // One view from each side is enough, also of those that were there before.
    const auto& views = preview_->sheets[static_cast<std::size_t>(sheet_)].views;
    const auto known = views.end() - (placing_->next ? 1 : 0);
    const bool isTaken = std::any_of(views.begin(), known, [&](const View& view) {
        return view.kind == drawing::ViewKind::Projected && view.parent == placing_->view &&
               std::hypot(view.direction.u - placement.direction.u, view.direction.v - placement.direction.v) < 1.0e-6;
    });
    return isTaken ? std::nullopt : std::optional(Placing::Other{at, placement});
}

void DrawingCanvas::PressPlacing(const QPointF& position) {
    for (const auto& [part, area] : CubeOfPlacing()) {
        if (area.contains(position)) {
            TurnBase(part);
            return;
        }
    }
    const auto frames = FramesOfPlacing();
    const std::size_t placed = std::min(frames.size(), 1U + placing_->others.size());
    for (std::size_t i = 0; i < placed; ++i) {
        if (frames[i].contains(position)) {
            held_ = static_cast<int>(i);
            dragFrom_ = FromScreen(position);
            setCursor(Qt::SizeAllCursor);
            return;
        }
    }
    if (const auto next = NextOfPlacing(position)) {
        placing_->others.push_back(*next);
        placing_->next.reset();
        emit PlacingChanged();
    }
}

void DrawingCanvas::MovePlacing(const QPointF& position) {
    const Vec2 at = FromScreen(position);
    if (held_ >= 0) {
        const Vec2 by{at.u - dragFrom_.u, at.v - dragFrom_.v};
        dragFrom_ = at;
        const auto shift = [](Vec2& place, const Vec2& step) { place = {place.u + step.u, place.v + step.v}; };
        if (held_ == 0) {
            shift(placing_->base, by);
            for (auto& other : placing_->others) {
                shift(other.at, by);
            }
        } else if (static_cast<std::size_t>(held_) <= placing_->others.size()) {
            shift(placing_->others[static_cast<std::size_t>(held_) - 1U].at, by);
        }
        emit PlacingChanged();
        return;
    }
    const auto parts = CubeOfPlacing();
    const auto part = std::find_if(parts.begin(), parts.end(), [&](const auto& each) { return each.second.contains(position); });
    auto next = part == parts.end() ? NextOfPlacing(position) : std::nullopt;
    const auto frames = FramesOfPlacing();
    const std::size_t placed = std::min(frames.size(), 1U + placing_->others.size());
    const bool isOver = std::any_of(frames.begin(), frames.begin() + static_cast<std::ptrdiff_t>(placed), [&](const QRectF& frame) { return frame.contains(position); });
    setCursor(part != parts.end() ? Qt::PointingHandCursor : isOver ? Qt::SizeAllCursor : next ? Qt::CrossCursor : Qt::ArrowCursor);
    cubePart_ = part == parts.end() ? -1 : part->first;
    if (next || placing_->next) {
        placing_->next = next;
        emit PlacingChanged();
    } else {
        Redraw();
    }
}

void DrawingCanvas::ReleasePlacing() {
    if (std::exchange(held_, -1) >= 0) {
        emit PlacingChanged();
    }
}

bool DrawingCanvas::KeyWhilePlacing(int key) {
    if (!placing_) {
        return false;
    }
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        emit PlacingEnded(true);
        return true;
    case Qt::Key_Escape:
        emit PlacingEnded(false);
        return true;
    case Qt::Key_Delete:
    case Qt::Key_Backspace: // Takes the last view back.
        if (!placing_->others.empty()) {
            placing_->others.pop_back();
            placing_->next.reset();
            emit PlacingChanged();
        }
        return true;
    default:
        return false;
    }
}

void DrawingCanvas::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    if (placing_ && placing_->next && held_ < 0) {
        placing_->next.reset();
        emit PlacingChanged();
    }
}

void DrawingCanvas::PaintPlacing(QPainter& painter) const {
    const View* base = BaseOfPlacing();
    if (!base) {
        return;
    }
    const auto frames = FramesOfPlacing();
    painter.save();
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(kGreen, 1.0, Qt::DotLine));
    for (std::size_t i = 1; i < frames.size(); ++i) {
        painter.drawRect(frames[i]);
        painter.drawLine(frames[0].center(), frames[i].center());
    }
    painter.drawRect(frames[0]);
    painter.setPen(QPen(kGreen, 3.0));
    const QRectF& frame = frames[0];
    const double corner = std::min({14.0, frame.width() / 3.0, frame.height() / 3.0});
    for (const auto& [at, x, y] : {std::tuple{frame.topLeft(), 1.0, 1.0}, std::tuple{frame.topRight(), -1.0, 1.0},
                                   std::tuple{frame.bottomLeft(), 1.0, -1.0}, std::tuple{frame.bottomRight(), -1.0, -1.0}}) {
        painter.drawPolyline(QPolygonF{at + QPointF(x * corner, 0.0), at, at + QPointF(0.0, y * corner)});
    }

    const QColor line(0x4a, 0x55, 0x63);
    const QColor lit(0x9c, 0xcb, 0xf5);
    for (const auto& [part, area] : CubeOfPlacing()) {
        const bool isHovered = part == cubePart_;
        painter.setPen(QPen(line, 1.2));
        if (part == kCorner) {
            painter.setBrush(isHovered ? lit : QColor(0xe3, 0xe7, 0xec));
            if (base->pictorial) {
                const QPointF middle = area.center();
                const double r = area.width() / 2.0;
                const auto at = [&](double degrees) {
                    const double angle = degrees * std::numbers::pi / 180.0;
                    return middle + QPointF(r * std::cos(angle), -r * std::sin(angle));
                };
                painter.drawPolygon(QPolygonF{at(30), at(90), at(150), at(210), at(270), at(330)});
                for (const double edge : {30.0, 150.0, 270.0}) {
                    painter.drawLine(middle, at(edge));
                }
                continue;
            }
            painter.drawRect(area);
            const Vec3 toward = drawing::TowardViewer(base->frame);
            for (const auto& face : kFaces) {
                const Frame usual = drawing::FrameOf(face.view);
                if (Dot(drawing::TowardViewer(usual), toward) < 0.999) {
                    continue;
                }
                painter.save();
                painter.translate(area.center());
                painter.rotate(-std::atan2(Dot(usual.right, base->frame.up), Dot(usual.right, base->frame.right)) * 180.0 / std::numbers::pi);
                QFont small = painter.font();
                small.setPixelSize(static_cast<int>(area.width() / 4.0));
                small.setBold(true);
                painter.setFont(small);
                painter.setPen(line);
                painter.drawText(QRectF(-area.width() / 2.0, -area.height() / 2.0, area.width(), area.height()), Qt::AlignCenter, tr(face.name));
                painter.restore();
            }
            continue;
        }
        painter.save();
        painter.translate(area.center());
        const double r = area.width() / 2.0;
        if (part == kClockwise || part == kCounterclockwise) {
            if (part == kCounterclockwise) {
                painter.scale(-1.0, 1.0);
            }
            painter.setPen(QPen(isHovered ? QColor(0x15, 0x65, 0xd8) : line, 2.0));
            painter.setBrush(Qt::NoBrush);
            const QRectF arc(-1.3 * r, -0.5 * r, 1.8 * r, 1.8 * r);
            painter.drawArc(arc, 0, 90 * 16);
            painter.setBrush(painter.pen().color());
            painter.setPen(Qt::NoPen);
            painter.drawPolygon(QPolygonF{QPointF(0.05 * r, 0.3 * r), QPointF(0.95 * r, 0.3 * r), QPointF(0.5 * r, 0.95 * r)});
        } else {
            painter.rotate(part == kRight ? 0.0 : part == kBelow ? 90.0 : part == kLeft ? 180.0 : 270.0);
            painter.setBrush(isHovered ? QColor(0x15, 0x65, 0xd8) : line);
            painter.setPen(Qt::NoPen);
            painter.drawPolygon(QPolygonF{QPointF(-0.35 * r, -0.7 * r), QPointF(0.5 * r, 0.0), QPointF(-0.35 * r, 0.7 * r)});
        }
        painter.restore();
    }
    painter.restore();
}

} // namespace spark3d::ui::desktop
