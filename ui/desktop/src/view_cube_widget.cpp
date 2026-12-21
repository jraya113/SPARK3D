#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QRectF>

#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

struct CubeButton {
    QRectF rect;
    QString label;
    viewport::StandardView view;
};

} // namespace

ViewCubeWidget::ViewCubeWidget(QWidget* parent)
    : QWidget(parent) {
    setFixedSize(112, 112);
    setAttribute(Qt::WA_TranslucentBackground);
    setToolTip(tr("Click a face to snap view; click ISO corner for isometric."));
    setCursor(Qt::PointingHandCursor);
}

void ViewCubeWidget::SetCameraState(const viewport::CameraState& state) {
    cameraState_ = state;
    update();
}

void ViewCubeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Subtle frosted backing disc
    p.setBrush(QColor(240, 244, 249, 200));
    p.setPen(QPen(QColor(150, 165, 185, 190), 1.2));
    p.drawRoundedRect(rect().adjusted(2, 2, -2, -2), 10, 10);

    // Central cube face grid (Front / Top / Bottom / Left / Right + ISO badge)
    const QFont f = font();
    QFont labelFont = f;
    labelFont.setPointSize(7);
    labelFont.setBold(true);
    p.setFont(labelFont);

    auto drawFace = [&](const QRectF& r, const QString& text, const QColor& fill) {
        p.setBrush(fill);
        p.setPen(QPen(QColor(70, 90, 115), 1.0));
        p.drawRoundedRect(r, 3, 3);
        p.setPen(QColor(25, 40, 60));
        p.drawText(r, Qt::AlignCenter, text);
    };

    drawFace(QRectF(36, 10, 40, 22), QStringLiteral("TOP"), QColor(218, 229, 242));
    drawFace(QRectF(10, 38, 22, 36), QStringLiteral("L"), QColor(200, 214, 232));
    drawFace(QRectF(36, 38, 40, 36), QStringLiteral("FRONT"), QColor(235, 242, 250));
    drawFace(QRectF(80, 38, 22, 36), QStringLiteral("R"), QColor(200, 214, 232));
    drawFace(QRectF(36, 80, 40, 22), QStringLiteral("BOT"), QColor(190, 205, 224));

    // Corner ISO & BACK quick buttons
    drawFace(QRectF(80, 10, 22, 22), QStringLiteral("ISO"), QColor(42, 114, 201));
    p.setPen(Qt::white);
    p.drawText(QRectF(80, 10, 22, 22), Qt::AlignCenter, QStringLiteral("ISO"));

    drawFace(QRectF(10, 80, 22, 22), QStringLiteral("BK"), QColor(180, 195, 214));
}

void ViewCubeWidget::mousePressEvent(QMouseEvent* event) {
    const QPointF pt = event->position();
    const std::array<CubeButton, 7> buttons{{
        {QRectF(36, 10, 40, 22), QStringLiteral("TOP"), viewport::StandardView::Top},
        {QRectF(10, 38, 22, 36), QStringLiteral("L"), viewport::StandardView::Left},
        {QRectF(36, 38, 40, 36), QStringLiteral("FRONT"), viewport::StandardView::Front},
        {QRectF(80, 38, 22, 36), QStringLiteral("R"), viewport::StandardView::Right},
        {QRectF(36, 80, 40, 22), QStringLiteral("BOT"), viewport::StandardView::Bottom},
        {QRectF(80, 10, 22, 22), QStringLiteral("ISO"), viewport::StandardView::Isometric},
        {QRectF(10, 80, 22, 22), QStringLiteral("BK"), viewport::StandardView::Back},
    }};
    for (const auto& btn : buttons) {
        if (btn.rect.contains(pt)) {
            emit ViewSelected(btn.view);
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

} // namespace spark3d::ui::desktop
