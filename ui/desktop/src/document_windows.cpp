// Shows all open documents at once. Only one is worked on, and the others are pictures until they are clicked.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_window.hpp"
#include "drawing_canvas.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QToolButton>

#include <cmath>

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

void DesktopWorkspace::BuildDocumentWindows() {
    documentArea_ = new QWidget(this);
    documentArea_->setObjectName(QStringLiteral("documentArea"));
    documentGrid_ = new QGridLayout(documentArea_);
    documentGrid_->setContentsMargins(0, 0, 0, 0);
    documentGrid_->setSpacing(0);
    viewportHost_ = new QWidget(documentArea_);
    viewportHost_->setObjectName(QStringLiteral("viewArea"));
    viewportHost_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    documentGrid_->addWidget(viewportHost_, 0, 0);
    setCentralWidget(documentArea_);
}

DocumentPicture DesktopWorkspace::PictureOfShown() const {
    if (drawingPage_ && drawingPage_->isVisible()) {
        return {drawingCanvas_->grab().toImage(), true};
    }
    return {viewport_ && viewport_->isVisible() ? viewport_->Picture() : QImage(), false};
}

void DesktopWorkspace::ArrangeWindows(WindowLayout wanted) {
    windowLayout_ = windowLayout_ == wanted ? WindowLayout::Single : wanted;
    ShowDocumentWindows();
    if (windowLayout_ != WindowLayout::Single && documents_.size() == 1) {
        emit StatusMessage(tr("Only one document is open. The next one that you open is shown beside it."));
    }
}

QWidget* DesktopWorkspace::MakeWindowTitle(const QString& name, bool isShown, QToolButton* tab, QToolButton* close) {
    auto* bar = new QWidget(documentArea_);
    bar->setObjectName(isShown ? QStringLiteral("shownWindowTitle") : QStringLiteral("windowTitle"));
    bar->setAttribute(Qt::WA_StyledBackground);
    bar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(4, 0, 0, 0);
    row->setSpacing(0);
    auto* title = new QToolButton(bar);
    title->setObjectName(QStringLiteral("windowName"));
    title->setText(name);
    title->setIcon(tab->icon().isNull() ? MakeCadIcon(QStringLiteral("part"), 16) : tab->icon());
    title->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // A long name must not make the window wider.
    auto* cross = new QToolButton(bar);
    cross->setObjectName(QStringLiteral("closeWindow"));
    cross->setText(close->text());
    cross->setToolTip(close->toolTip());
    for (auto* button : {title, cross}) {
        button->setFocusPolicy(Qt::NoFocus);
        button->setAutoRaise(true);
    }
    connect(title, &QToolButton::clicked, tab, &QToolButton::click);
    connect(cross, &QToolButton::clicked, close, &QToolButton::click);
    row->addWidget(title, 1);
    row->addWidget(cross);
    return bar;
}

void DesktopWorkspace::ShowDocumentWindows() {
    for (auto* widget : windowParts_) {
        documentGrid_->removeWidget(widget);
        widget->hide();
        widget->deleteLater(); // The click that led here can come from it.
    }
    windowParts_.clear();
    windowTitle_ = nullptr;
    for (int i = 0; i < documentGrid_->rowCount(); ++i) {
        documentGrid_->setRowStretch(i, 0);
    }
    for (int i = 0; i < documentGrid_->columnCount(); ++i) {
        documentGrid_->setColumnStretch(i, 0);
    }
    documentGrid_->removeWidget(viewportHost_);

    for (const auto& [name, layout] : {std::pair{"sideBySideButton", WindowLayout::SideBySide}, std::pair{"stackWindowsButton", WindowLayout::Stacked}}) {
        if (auto* button = findChild<QToolButton*>(QString::fromLatin1(name))) {
            button->setChecked(windowLayout_ == layout);
        }
    }
    const int count = static_cast<int>(documents_.size());
    const bool isTiled = windowLayout_ != WindowLayout::Single && count > 1 && !atHome_ && !pdmShown_ && !byTouch_;
    documentGrid_->setSpacing(isTiled ? 2 : 0);
    if (!isTiled) {
        documentGrid_->addWidget(viewportHost_, 0, 0);
        documentGrid_->setRowStretch(0, 1);
        documentGrid_->setColumnStretch(0, 1);
        return;
    }
    constexpr int kMostInOneRow = 3;
    const int square = static_cast<int>(std::ceil(std::sqrt(count)));
    const int columns = count > kMostInOneRow ? square : windowLayout_ == WindowLayout::SideBySide ? count : 1;
    for (int i = 0; i < count; ++i) {
        const auto& document = documents_[static_cast<std::size_t>(i)];
        const bool isShown = document == shown_;
        const int row = 2 * (i / columns);
        const int column = i % columns;
        const auto [tab, close] = ButtonsOf(*document);
        // The last one takes the places that are left over.
        const int span = i + 1 == count ? columns - column : 1;
        auto* title = MakeWindowTitle(tab->text(), isShown, tab, close);
        documentGrid_->addWidget(title, row, column, 1, span);
        windowParts_.push_back(title);
        QWidget* content = viewportHost_;
        if (isShown) {
            windowTitle_ = title->findChild<QToolButton*>(QStringLiteral("windowName"));
        } else {
            auto* window = new DocumentWindow(PictureOfAside(*document), tab->text(), documentArea_);
            connect(window, &DocumentWindow::clicked, tab, &QToolButton::click);
            windowParts_.push_back(window);
            content = window;
        }
        documentGrid_->addWidget(content, row + 1, column, 1, span);
        documentGrid_->setRowStretch(row + 1, 1);
        documentGrid_->setColumnStretch(column, 1);
        title->show();
        content->show();
    }
}

} // namespace spark3d::ui::desktop
