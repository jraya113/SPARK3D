#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;
};

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Normalize(const Vec3& v) {
    const double len = std::sqrt(Dot(v, v));
    if (len <= 1.0e-9) return {0.0, 0.0, 1.0};
    return {v.x / len, v.y / len, v.z / len};
}

} // namespace

ViewCubeWidget::ViewCubeWidget(QWidget* parent)
    : QWidget(parent) {
    setFixedSize(116, 116);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setToolTip(tr("Click a face to snap view; click Home icon for Isometric."));
    setCursor(Qt::PointingHandCursor);
    cameraState_.position = {196.586, -116.586, 137.269};
    cameraState_.focalPoint = {50.0, 30.0, 20.0};
    cameraState_.viewUp = {0.0, 0.0, 1.0};
}

void ViewCubeWidget::SetCameraState(const viewport::CameraState& state) {
    cameraState_ = state;
    update();
}

QRectF ViewCubeWidget::HomeButtonRect() const noexcept {
    return QRectF(6.0, 6.0, 22.0, 22.0);
}

std::vector<ViewCubeWidget::ProjectedFace> ViewCubeWidget::ComputeVisibleFaces() const {
    const Vec3 pos{cameraState_.position[0], cameraState_.position[1], cameraState_.position[2]};
    const Vec3 fp{cameraState_.focalPoint[0], cameraState_.focalPoint[1], cameraState_.focalPoint[2]};
    const Vec3 upHint{cameraState_.viewUp[0], cameraState_.viewUp[1], cameraState_.viewUp[2]};

    // Camera basis: `camDir` points from focalPoint TOWARD camera eye.
    const Vec3 camDir = Normalize(Sub(pos, fp));
    const Vec3 right = Normalize(Cross(upHint, camDir));
    const Vec3 up = Normalize(Cross(camDir, right));

    const double cx = width() * 0.52;
    const double cy = height() * 0.53;
    const double scale = 30.0;

    // Cube corners in world coordinates [-1, 1]^3
    const std::array<Vec3, 8> corners{{
        {-1, -1, -1}, {+1, -1, -1}, {+1, +1, -1}, {-1, +1, -1},
        {-1, -1, +1}, {+1, -1, +1}, {+1, +1, +1}, {-1, +1, +1},
    }};

    auto project = [&](const Vec3& c) -> QPointF {
        const double px = Dot(c, right);
        const double py = Dot(c, up);
        const double pz = Dot(c, camDir);
        const double persp = 4.5 / (4.5 - pz * 0.45);
        return QPointF(cx + px * scale * persp, cy - py * scale * persp);
    };

    struct FaceDef {
        std::array<int, 4> idx;
        Vec3 normal;
        const char* label;
        viewport::StandardView view;
    };

    const std::array<FaceDef, 6> faces{{
        {{0, 1, 5, 4}, {0, -1, 0}, "FRONT", viewport::StandardView::Front},
        {{2, 3, 7, 6}, {0, +1, 0}, "BACK", viewport::StandardView::Back},
        {{1, 2, 6, 5}, {+1, 0, 0}, "RIGHT", viewport::StandardView::Right},
        {{3, 0, 4, 7}, {-1, 0, 0}, "LEFT", viewport::StandardView::Left},
        {{4, 5, 6, 7}, {0, 0, +1}, "TOP", viewport::StandardView::Top},
        {{3, 2, 1, 0}, {0, 0, -1}, "BOT", viewport::StandardView::Bottom},
    }};

    const Vec3 lightDir = Normalize({0.45, -0.55, 0.72});
    std::vector<ProjectedFace> visible;
    for (const auto& f : faces) {
        const double facing = Dot(f.normal, camDir);
        if (facing <= 0.01) {
            continue;
        }
        ProjectedFace pf;
        for (int i : f.idx) {
            pf.poly << project(corners[static_cast<std::size_t>(i)]);
        }
        pf.label = QString::fromLatin1(f.label);
        pf.view = f.view;
        pf.depth = facing;
        pf.shade = std::clamp(0.72 + 0.28 * std::max(0.0, Dot(f.normal, lightDir)), 0.65, 1.0);
        visible.push_back(std::move(pf));
    }

    std::sort(visible.begin(), visible.end(),
              [](const ProjectedFace& a, const ProjectedFace& b) { return a.depth < b.depth; });
    return visible;
}

void ViewCubeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Subtle Inventor compass ring beneath the 3D cube
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(148, 163, 184, 110), 2.0));
    p.drawEllipse(QPointF(width() * 0.52, height() * 0.58), 44.0, 26.0);

    const auto faces = ComputeVisibleFaces();
    QFont lf = font();
    lf.setPixelSize(10);
    lf.setBold(true);
    p.setFont(lf);

    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto& pf = faces[i];
        const bool hovered = (static_cast<int>(i) == hoveredFaceIdx_);
        const int base = static_cast<int>(std::lround(238.0 * pf.shade));
        const QColor fill = hovered
                                ? QColor(147, 197, 253, 240)
                                : QColor(base, std::min(255, base + 4), std::min(255, base + 10), 240);
        p.setBrush(fill);
        p.setPen(QPen(hovered ? QColor(37, 99, 235) : QColor(100, 116, 139), hovered ? 1.8 : 1.2));
        p.drawPolygon(pf.poly);

        // Centered face label
        QPointF center(0.0, 0.0);
        for (const auto& pt : pf.poly) center += pt;
        center /= static_cast<double>(pf.poly.size());
        p.setPen(hovered ? QColor(15, 23, 42) : QColor(51, 65, 85));
        p.drawText(QRectF(center.x() - 26.0, center.y() - 9.0, 52.0, 18.0),
                   Qt::AlignCenter, pf.label);
    }

    // Inventor-style Home button (top-left of ViewCube)
    const QRectF hr = HomeButtonRect();
    p.setBrush(homeHovered_ ? QColor(219, 234, 254, 245) : QColor(248, 250, 252, 225));
    p.setPen(QPen(homeHovered_ ? QColor(37, 99, 235) : QColor(148, 163, 184), 1.1));
    p.drawRoundedRect(hr, 4, 4);
    QPainterPath house;
    house.moveTo(hr.left() + 5, hr.top() + 11);
    house.lineTo(hr.center().x(), hr.top() + 5);
    house.lineTo(hr.right() - 5, hr.top() + 11);
    house.lineTo(hr.right() - 6.5, hr.top() + 11);
    house.lineTo(hr.right() - 6.5, hr.bottom() - 5);
    house.lineTo(hr.left() + 6.5, hr.bottom() - 5);
    house.lineTo(hr.left() + 6.5, hr.top() + 11);
    house.closeSubpath();
    p.setBrush(QColor(51, 65, 85));
    p.setPen(Qt::NoPen);
    p.drawPath(house);
}

void ViewCubeWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pt = event->position();
    const bool overHome = HomeButtonRect().contains(pt);
    int hit = -1;
    if (!overHome) {
        const auto faces = ComputeVisibleFaces();
        for (int i = static_cast<int>(faces.size()) - 1; i >= 0; --i) {
            if (faces[static_cast<std::size_t>(i)].poly.containsPoint(pt, Qt::OddEvenFill)) {
                hit = i;
                break;
            }
        }
    }
    if (hit != hoveredFaceIdx_ || overHome != homeHovered_) {
        hoveredFaceIdx_ = hit;
        homeHovered_ = overHome;
        update();
    }
}

void ViewCubeWidget::mousePressEvent(QMouseEvent* event) {
    const QPointF pt = event->position();
    if (HomeButtonRect().contains(pt)) {
        emit ViewSelected(viewport::StandardView::Isometric);
        return;
    }
    const auto faces = ComputeVisibleFaces();
    for (int i = static_cast<int>(faces.size()) - 1; i >= 0; --i) {
        if (faces[static_cast<std::size_t>(i)].poly.containsPoint(pt, Qt::OddEvenFill)) {
            emit ViewSelected(faces[static_cast<std::size_t>(i)].view);
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void ViewCubeWidget::leaveEvent(QEvent*) {
    if (hoveredFaceIdx_ != -1 || homeHovered_) {
        hoveredFaceIdx_ = -1;
        homeHovered_ = false;
        update();
    }
}

} // namespace spark3d::ui::desktop
