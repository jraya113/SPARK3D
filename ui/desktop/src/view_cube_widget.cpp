#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include "theme.hpp"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec3;
using viewport::CubeZone;

// The widget is drawn on a square of this size and then scaled to its real one.
constexpr double kCanvas = 150.0;
constexpr QPointF kCenter{74.0, 78.0};
constexpr double kHalfSide = 31.0; // Of the cube, in canvas units
constexpr double kEdge = 0.56;     // Edges and corners start here, on a side that goes from -1 to 1.
constexpr double kRingInside = 1.62;
constexpr double kRingOutside = 1.95;
constexpr double kRingDepth = -1.25;
constexpr QRectF kHome{5.0, 5.0, 23.0, 23.0};
constexpr QRectF kMenu{126.0, 126.0, 20.0, 20.0};
constexpr QRectF kRollLeft{97.0, 4.0, 23.0, 23.0};
constexpr QRectF kRollRight{122.0, 4.0, 23.0, 23.0};
constexpr double kDragStart = 4.0; // Widget pixels

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Mix(const Vec3& a, double fa, const Vec3& b, double fb, const Vec3& c, double fc) {
    return {a.x * fa + b.x * fb + c.x * fc, a.y * fa + b.y * fb + c.y * fc, a.z * fa + b.z * fb + c.z * fc};
}

QPainterPath PathOf(const QPolygonF& polygon) {
    QPainterPath path;
    path.addPolygon(polygon);
    path.closeSubpath();
    return path;
}

int SizeOf(CubeSize size) {
    switch (size) {
    case CubeSize::Tiny: return 88;
    case CubeSize::Small: return 116;
    case CubeSize::Normal: return 150;
    case CubeSize::Large: return 200;
    }
    return 150;
}

/// A three-quarter circle with an arrow head at its end.
void DrawRollArrow(QPainter& p, const QRectF& box, bool clockwise, const QColor& color) {
    p.save();
    p.translate(box.center());
    if (!clockwise) {
        p.scale(-1.0, 1.0);
    }
    constexpr double kRadius = 6.5;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color, 2.4, Qt::SolidLine, Qt::FlatCap));
    p.drawArc(QRectF(-kRadius, -kRadius, 2 * kRadius, 2 * kRadius), 0, 250 * 16);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPolygon(QPolygonF({{kRadius - 4.2, -0.8}, {kRadius + 4.2, -0.8}, {kRadius, 5.2}}));
    p.restore();
}

} // namespace

/// A side of the cube: which way it faces, and how its label lies on it.
struct ViewCubeWidget::Side {
    CubeZone normal;
    CubeZone right;
    CubeZone up;
    const char* label;

    /// The zone at a column and a row, each -1, 0 or 1.
    [[nodiscard]] CubeZone At(int column, int row) const {
        return {normal.x + column * right.x + row * up.x, normal.y + column * right.y + row * up.y,
                normal.z + column * right.z + row * up.z};
    }

    static const std::array<Side, 6>& All() {
        static const std::array<Side, 6> kSides{{
            {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}, QT_TRANSLATE_NOOP("ViewCube", "FRONT")},
            {{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}, QT_TRANSLATE_NOOP("ViewCube", "BACK")},
            {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, QT_TRANSLATE_NOOP("ViewCube", "RIGHT")},
            {{-1, 0, 0}, {0, -1, 0}, {0, 0, 1}, QT_TRANSLATE_NOOP("ViewCube", "LEFT")},
            {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}, QT_TRANSLATE_NOOP("ViewCube", "TOP")},
            {{0, 0, -1}, {1, 0, 0}, {0, -1, 0}, QT_TRANSLATE_NOOP("ViewCube", "BOTTOM")},
        }};
        return kSides;
    }
};

/// Puts points of the cube, which goes from -1 to 1, on the canvas.
struct ViewCubeWidget::Screen {
    viewport::CubeFrame frame;
    viewport::CameraAxes axes;
    bool perspective = true;

    [[nodiscard]] Vec3 InModel(double x, double y, double z) const {
        return Mix(frame.right, x, frame.back, y, frame.up, z);
    }
    [[nodiscard]] QPointF At(double x, double y, double z) const {
        const Vec3 point = InModel(x, y, z);
        const double nearness = -Dot(point, axes.forward);
        const double scale = kHalfSide * (perspective ? 4.5 / (4.5 - 0.45 * nearness) : 1.0);
        return kCenter + QPointF(Dot(point, axes.right), -Dot(point, axes.up)) * scale;
    }
    /// A place on a side, given along its label.
    [[nodiscard]] QPointF On(const Side& side, double a, double b) const {
        return At(side.normal.x + a * side.right.x + b * side.up.x, side.normal.y + a * side.right.y + b * side.up.y,
                  side.normal.z + a * side.right.z + b * side.up.z);
    }
    [[nodiscard]] QPolygonF Area(const Side& side, double a0, double b0, double a1, double b1) const {
        return QPolygonF({On(side, a0, b1), On(side, a1, b1), On(side, a1, b0), On(side, a0, b0)});
    }
    /// The part of a side that belongs to a zone.
    [[nodiscard]] QPolygonF Area(const Side& side, int column, int row) const {
        const auto from = [](int i) { return i < 0 ? -1.0 : (i == 0 ? -kEdge : kEdge); };
        const auto to = [](int i) { return i < 0 ? -kEdge : (i == 0 ? kEdge : 1.0); };
        return Area(side, from(column), from(row), to(column), to(row));
    }
    [[nodiscard]] bool Shows(const Side& side) const {
        const QPolygonF area = Area(side, -1.0, -1.0, 1.0, 1.0);
        const QPointF across = area[1] - area[0];
        const QPointF down = area[3] - area[0];
        return across.x() * down.y() - across.y() * down.x() > 60.0; // Seen from outside, and not edge-on
    }
    /// A place around the compass, from the right side of the cube towards its back.
    [[nodiscard]] QPointF OnRing(double radius, double angle) const {
        return At(radius * std::cos(angle), radius * std::sin(angle), kRingDepth);
    }
    [[nodiscard]] QPainterPath Ring() const {
        QPolygonF outside;
        QPolygonF inside;
        for (int i = 0; i < 72; ++i) {
            const double angle = i * std::numbers::pi / 36.0;
            outside << OnRing(kRingOutside, angle);
            inside << OnRing(kRingInside, angle);
        }
        QPainterPath ring = PathOf(outside);
        ring.addPath(PathOf(inside));
        ring.setFillRule(Qt::OddEvenFill);
        return ring;
    }
};

ViewCubeWidget::ViewCubeWidget(QWidget* parent)
    : QWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setToolTip(tr("Click a side, edge or corner to look from there. Drag to turn the model."));
    camera_ = viewport::FacingCamera(camera_, {}, {1.0, -1.0, 0.8}, {0.0, 0.0, 1.0});
    SetOptions(options_);
}

void ViewCubeWidget::SetCameraState(const viewport::CameraState& state) {
    camera_ = state;
    if (!dragging_ && mouseIsNear_) {
        SetHover(HitAt(lastPoint_));
    }
    update();
}

void ViewCubeWidget::SetOptions(const ViewOptions& options) {
    options_ = options;
    const int size = SizeOf(options.size);
    setFixedSize(size, size);
    update();
}

void ViewCubeWidget::SetDocumentView(const DocumentView& view) {
    view_ = view;
    update();
}

double ViewCubeWidget::Zoom() const {
    return width() / kCanvas;
}

ViewCubeWidget::Screen ViewCubeWidget::MakeScreen() const {
    return {view_.frame, viewport::AxesOf(camera_), !camera_.parallelProjection};
}

Vec3 ViewCubeWidget::CompassDirection(int index) const {
    // North is behind the cube. A positive angle turns it clockwise, towards the right side.
    const double angle = (90.0 - view_.north - 90.0 * index) * std::numbers::pi / 180.0;
    return Mix(view_.frame.right, std::cos(angle), view_.frame.back, std::sin(angle), view_.frame.up, 0.0);
}

std::vector<ViewCubeWidget::Target> ViewCubeWidget::Targets() const {
    const Screen screen = MakeScreen();
    std::vector<Target> out;
    const auto button = [&out](Part part, const QRectF& box) {
        QPainterPath area;
        area.addRect(box);
        out.push_back({{part, {}, 0}, area});
    };
    const auto compass = [&]() {
        if (!view_.compass) {
            return;
        }
        out.push_back({{Part::Compass, {}, 0}, screen.Ring()});
        for (int i = 0; i < 4; ++i) {
            const Vec3 to = CompassDirection(i);
            const double angle = std::atan2(Dot(to, view_.frame.back), Dot(to, view_.frame.right));
            QPainterPath area;
            area.addEllipse(screen.OnRing(0.5 * (kRingInside + kRingOutside), angle), 7.0, 7.0);
            out.push_back({{Part::CompassPoint, {}, i}, area});
        }
    };
    const bool fromBelow = Dot(screen.axes.forward, view_.frame.up) > 0.0;
    if (!fromBelow) {
        compass();
    }
    for (const Side& side : Side::All()) {
        if (!screen.Shows(side)) {
            continue;
        }
        for (int row = -1; row <= 1; ++row) {
            for (int column = -1; column <= 1; ++column) {
                out.push_back({{Part::Zone, side.At(column, row), 0}, PathOf(screen.Area(side, column, row))});
            }
        }
    }
    if (fromBelow) {
        compass();
    }
    button(Part::Home, kHome);
    button(Part::Menu, kMenu);
    if (const CubeZone face = viewport::FaceInView(camera_, view_.frame); !face.IsNone()) {
        button(Part::RollLeft, kRollLeft);
        button(Part::RollRight, kRollRight);
        int index = 0;
        for (const Side& side : Side::All()) {
            const Vec3 normal = viewport::DirectionOf(side.normal, view_.frame);
            const QPointF way(Dot(normal, screen.axes.right), -Dot(normal, screen.axes.up));
            if (std::hypot(way.x(), way.y()) < 0.5) {
                continue; // The side in view and the one behind it
            }
            const QPointF across(-way.y(), way.x());
            const QPointF at = kCenter + way * (kHalfSide + 11.0);
            out.push_back({{Part::Neighbor, side.normal, index++},
                           PathOf(QPolygonF({at + across * 7.0, at - across * 7.0, at + way * 9.0}))});
        }
    }
    return out;
}

ViewCubeWidget::Hit ViewCubeWidget::HitAt(const QPointF& widgetPoint) const {
    const QPointF at = widgetPoint / Zoom();
    const auto targets = Targets();
    for (auto it = targets.rbegin(); it != targets.rend(); ++it) {
        if (it->area.contains(at)) {
            return it->hit;
        }
    }
    return {};
}

QPointF ViewCubeWidget::PointOf(const CubeZone& zone) const {
    for (const auto& target : Targets()) {
        if (target.hit.part == Part::Zone && target.hit.zone == zone) {
            return target.area.boundingRect().center() * Zoom();
        }
    }
    return {};
}

QPointF ViewCubeWidget::PointOf(Part part, int index) const {
    for (const auto& target : Targets()) {
        if (target.hit.part == part && target.hit.index == index) {
            // The middle of the ring is empty.
            return (part == Part::Compass ? MakeScreen().OnRing(0.5 * (kRingInside + kRingOutside), -0.8)
                                          : target.area.boundingRect().center()) *
                   Zoom();
        }
    }
    return {};
}

void ViewCubeWidget::DrawCube(QPainter& p, const Screen& screen) const {
    const Theme& theme = CurrentTheme();
    // The light is fixed to the viewer, so that the sides stay apart from every direction.
    const Vec3 light = Mix(screen.axes.right, -0.35, screen.axes.up, 0.75, screen.axes.forward, -0.56);
    QFont font = this->font();
    font.setPixelSize(27);
    font.setBold(true);
    for (const Side& side : Side::All()) {
        if (!screen.Shows(side)) {
            continue;
        }
        const double bright = std::clamp(Dot(viewport::DirectionOf(side.normal, view_.frame), light), 0.0, 1.0);
        const auto between = [bright](int shade, int light) { return static_cast<int>(shade + bright * (light - shade)); };
        const QPolygonF all = screen.Area(side, -1.0, -1.0, 1.0, 1.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(between(theme.cubeShade.red(), theme.cubeLight.red()), between(theme.cubeShade.green(), theme.cubeLight.green()),
                          between(theme.cubeShade.blue(), theme.cubeLight.blue())));
        p.drawPolygon(all);

        for (int row = -1; row <= 1; ++row) {
            for (int column = -1; column <= 1; ++column) {
                if (hover_.part == Part::Zone && side.At(column, row) == hover_.zone) {
                    p.setBrush(QColor(110, 176, 250));
                    p.drawPolygon(screen.Area(side, column, row));
                }
            }
        }
        if (mouseIsNear_) {
            p.setPen(QPen(QColor(90, 104, 122, 70), 0.7));
            for (const double line : {-kEdge, kEdge}) {
                p.drawLine(screen.On(side, line, -1.0), screen.On(side, line, 1.0));
                p.drawLine(screen.On(side, -1.0, line), screen.On(side, 1.0, line));
            }
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(84, 98, 116), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolygon(all);

        QTransform onSide;
        const QPolygonF paper({{0.0, 0.0}, {120.0, 0.0}, {120.0, 120.0}, {0.0, 120.0}});
        if (QTransform::quadToQuad(paper, all, onSide)) {
            p.save();
            p.setTransform(onSide, true);
            p.setFont(font);
            p.setPen(QColor(40, 52, 68));
            p.drawText(QRectF(0.0, 0.0, 120.0, 120.0), Qt::AlignCenter, QCoreApplication::translate("ViewCube", side.label));
            p.restore();
        }
    }
}

void ViewCubeWidget::DrawCompass(QPainter& p, const Screen& screen) const {
    if (!view_.compass) {
        return;
    }
    const Theme& theme = CurrentTheme();
    const bool onRing = hover_.part == Part::Compass;
    p.setPen(QPen(onRing ? theme.accent : QColor(120, 134, 152), 1.0));
    p.setBrush(theme.compass);
    p.drawPath(screen.Ring());
    QFont font = this->font();
    font.setPixelSize(11);
    font.setBold(true);
    p.setFont(font);
    const std::array<QString, 4> letters{tr("N"), tr("E"), tr("S"), tr("W")};
    for (const auto& target : Targets()) {
        if (target.hit.part != Part::CompassPoint) {
            continue;
        }
        const bool hovered = target.hit == hover_;
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(110, 176, 250));
            p.drawPath(target.area);
        }
        p.setPen(theme.dark && !hovered ? QColor(236, 240, 246) : QColor(40, 52, 68));
        p.drawText(target.area.boundingRect(), Qt::AlignCenter, letters[static_cast<std::size_t>(target.hit.index)]);
    }
}

void ViewCubeWidget::DrawButtons(QPainter& p) const {
    const Theme& theme = CurrentTheme();
    const auto color = [&](Part part) { return hover_.part == part ? theme.accent : theme.faintText; };

    const QPointF home = kHome.center();
    p.setPen(QPen(color(Part::Home), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(theme.surface);
    p.drawPolygon(QPolygonF({home + QPointF(-6, -1), home + QPointF(6, -1), home + QPointF(6, 8), home + QPointF(-6, 8)}));
    p.drawPolygon(QPolygonF({home + QPointF(-9, -0.5), home + QPointF(0, -8.5), home + QPointF(9, -0.5)}));
    p.drawLine(home + QPointF(0, 4), home + QPointF(0, 8));
    if (!mouseIsNear_) {
        return;
    }

    const QPointF menu = kMenu.center();
    p.setBrush(theme.surface);
    p.setPen(QPen(color(Part::Menu), 1.2));
    p.drawRoundedRect(kMenu.adjusted(2, 2, -2, -2), 3, 3);
    p.setPen(Qt::NoPen);
    p.setBrush(color(Part::Menu));
    p.drawPolygon(QPolygonF({menu + QPointF(-4, -2), menu + QPointF(4, -2), menu + QPointF(0, 3)}));

    for (const auto& target : Targets()) {
        if (target.hit.part == Part::Neighbor) {
            p.setPen(QPen(theme.surface, 1.0));
            p.setBrush(target.hit == hover_ ? theme.accent : theme.faintText);
            p.drawPath(target.area);
        } else if (target.hit.part == Part::RollLeft || target.hit.part == Part::RollRight) {
            DrawRollArrow(p, target.area.boundingRect(), target.hit.part == Part::RollRight, color(target.hit.part));
        }
    }
}

void ViewCubeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(Zoom(), Zoom());
    if (!mouseIsNear_) {
        p.setOpacity(options_.inactiveOpacity / 100.0);
    }
    const Screen screen = MakeScreen();
    const bool fromBelow = Dot(screen.axes.forward, view_.frame.up) > 0.0;
    if (!fromBelow) {
        DrawCompass(p, screen);
    }
    DrawCube(p, screen);
    if (fromBelow) {
        DrawCompass(p, screen);
    }
    DrawButtons(p);
}

void ViewCubeWidget::SetHover(const Hit& hit) {
    if (hit != hover_) {
        hover_ = hit;
        update();
    }
    setCursor(hit.part == Part::None ? Qt::ArrowCursor : Qt::PointingHandCursor);
}

void ViewCubeWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pressed_ = HitAt(event->position());
        pressPoint_ = event->position();
        lastPoint_ = pressPoint_;
    }
    event->accept(); // A click beside the cube must not reach the model.
}

void ViewCubeWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPointF at = event->position();
    const bool canDrag = pressed_.part == Part::Zone || pressed_.part == Part::Compass ||
                         pressed_.part == Part::CompassPoint;
    if (!dragging_ && canDrag && (at - pressPoint_).manhattanLength() >= kDragStart) {
        dragging_ = true;
        setCursor(Qt::ClosedHandCursor);
        emit DragStarted();
    }
    const QPointF moved = (at - lastPoint_) / (kHalfSide * Zoom()); // The cube follows the mouse.
    lastPoint_ = at;
    if (!dragging_) {
        if (pressed_.part == Part::None) {
            SetHover(HitAt(at));
        }
    } else if (pressed_.part == Part::Zone) {
        emit Dragged(moved.x(), moved.y());
    } else {
        emit CompassDragged(moved.x());
    }
    event->accept();
}

void ViewCubeWidget::mouseReleaseEvent(QMouseEvent* event) {
    event->accept();
    if (event->button() == Qt::RightButton) {
        emit MenuRequested(event->globalPosition().toPoint());
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const Hit pressed = std::exchange(pressed_, {});
    if (std::exchange(dragging_, false)) {
        SetHover(HitAt(event->position()));
        emit DragFinished();
        return;
    }
    if (pressed != HitAt(event->position())) {
        return;
    }
    switch (pressed.part) {
    case Part::None:
    case Part::Compass: break;
    case Part::Zone:
    case Part::Neighbor: emit ViewRequested(viewport::DirectionOf(pressed.zone, view_.frame)); break;
    case Part::CompassPoint: emit ViewRequested(CompassDirection(pressed.index)); break;
    case Part::Home: emit HomeRequested(); break;
    case Part::Menu: emit MenuRequested(mapToGlobal((kMenu.bottomLeft() * Zoom()).toPoint())); break;
    case Part::RollLeft:
    case Part::RollRight: emit RollRequested(pressed.part == Part::RollRight); break;
    }
}

void ViewCubeWidget::enterEvent(QEnterEvent* event) {
    mouseIsNear_ = true;
    lastPoint_ = event->position();
    update();
}

void ViewCubeWidget::leaveEvent(QEvent*) {
    mouseIsNear_ = false;
    hover_ = {};
    update();
}

} // namespace spark3d::ui::desktop
