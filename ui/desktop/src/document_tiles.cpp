#include "document_tiles.hpp"

#include "document_window.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QToolButton>

#include <cmath>
#include <cstddef>
#include <utility>

namespace spark3d::ui::desktop {

DocumentTiles::DocumentTiles(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {
    documentArea_ = new QWidget(&workspace);
    documentArea_->setObjectName(QStringLiteral("documentArea"));
    documentGrid_ = new QGridLayout(documentArea_);
    documentGrid_->setContentsMargins(0, 0, 0, 0);
    documentGrid_->setSpacing(0);
    workspace_.viewportHost_ = new QWidget(documentArea_);
    workspace_.viewportHost_->setObjectName(QStringLiteral("viewArea"));
    workspace_.viewportHost_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    documentGrid_->addWidget(workspace_.viewportHost_, 0, 0);
    workspace_.setCentralWidget(documentArea_);
}

void DocumentTiles::SetTitle(const QString& title) {
    if (windowTitle_) {
        windowTitle_->setText(title);
    }
}

void DocumentTiles::ArrangeWindows(WindowLayout wanted) {
    windowLayout_ = windowLayout_ == wanted ? WindowLayout::Single : wanted;
    ShowDocumentWindows();
    if (windowLayout_ != WindowLayout::Single && workspace_.documents_.size() == 1) {
        emit workspace_.StatusMessage(tr("Only one document is open. The next one that you open is shown beside it."));
    }
}

QWidget* DocumentTiles::MakeWindowTitle(const QString& name, bool isShown, QToolButton* tab, QToolButton* close) {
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

void DocumentTiles::ShowDocumentWindows() {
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
    documentGrid_->removeWidget(workspace_.viewportHost_);

    for (const auto& [name, layout] : {std::pair{"sideBySideButton", WindowLayout::SideBySide}, std::pair{"stackWindowsButton", WindowLayout::Stacked}}) {
        if (auto* button = workspace_.findChild<QToolButton*>(QString::fromLatin1(name))) {
            button->setChecked(windowLayout_ == layout);
        }
    }
    const int count = static_cast<int>(workspace_.documents_.size());
    const bool isTiled = windowLayout_ != WindowLayout::Single && count > 1 && !workspace_.atHome_ && !workspace_.pdmShown_ && !workspace_.byTouch_;
    documentGrid_->setSpacing(isTiled ? 2 : 0);
    if (!isTiled) {
        documentGrid_->addWidget(workspace_.viewportHost_, 0, 0);
        documentGrid_->setRowStretch(0, 1);
        documentGrid_->setColumnStretch(0, 1);
        return;
    }
    constexpr int kMostInOneRow = 3;
    const int square = static_cast<int>(std::ceil(std::sqrt(count)));
    const int columns = count > kMostInOneRow ? square : windowLayout_ == WindowLayout::SideBySide ? count : 1;
    for (int i = 0; i < count; ++i) {
        const auto& document = workspace_.documents_[static_cast<std::size_t>(i)];
        const bool isShown = document == workspace_.shown_;
        const int row = 2 * (i / columns);
        const int column = i % columns;
        const auto [tab, close] = workspace_.ButtonsOf(*document);
        // The last one takes the places that are left over.
        const int span = i + 1 == count ? columns - column : 1;
        auto* title = MakeWindowTitle(tab->text(), isShown, tab, close);
        documentGrid_->addWidget(title, row, column, 1, span);
        windowParts_.push_back(title);
        QWidget* content = workspace_.viewportHost_;
        if (isShown) {
            windowTitle_ = title->findChild<QToolButton*>(QStringLiteral("windowName"));
        } else {
            auto* window = new DocumentWindow(workspace_.PictureOfAside(*document), tab->text(), documentArea_);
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
