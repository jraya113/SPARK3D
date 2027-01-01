// The pictures of the documents that are shown beside the one that is worked on.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_window.hpp"
#include "drawing_canvas.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QPainter>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

DocumentWindow::DocumentWindow(DocumentPicture picture, const QString& name, QWidget* parent)
    : QAbstractButton(parent),
      picture_(std::move(picture)) {
    setObjectName(QStringLiteral("documentWindow"));
    setText(name);
    setAccessibleName(name);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setToolTip(tr("Click to work on %1").arg(name));
    setMinimumSize(80, 60);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored); // All documents get the same room.
}

void DocumentWindow::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), palette().window());
    const QImage& image = picture_.image;
    if (image.isNull()) {
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(rect(), Qt::AlignCenter, text());
        return;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QSizeF size = image.size();
    const double across = width() / size.width();
    const double down = height() / size.height();
    const double scale = picture_.isSheet ? std::min(across, down) : down;
    QRectF place(QPointF(), size * scale);
    place.moveCenter(QRectF(rect()).center());
    // The background goes on beside the picture.
    if (picture_.isSheet) {
        painter.fillRect(rect(), image.pixelColor(0, 0));
    } else if (place.left() > 0.0) {
        painter.drawImage(QRectF(rect()), image, QRectF(0, 0, 1, size.height()));
    }
    painter.drawImage(place, image);
}

DocumentPicture DesktopWorkspace::PictureOfShown() const {
    if (drawingPage_ && drawingPage_->isVisible()) {
        return {drawingCanvas_->grab().toImage(), true};
    }
    return {viewport_ && viewport_->isVisible() ? viewport_->Picture() : QImage(), false};
}

} // namespace spark3d::ui::desktop
