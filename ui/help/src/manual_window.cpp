#include "spark3d/ui/help/manual_window.hpp"

#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QLineEdit>
#include <QPalette>
#include <QPixmap>
#include <QPointer>
#include <QScrollBar>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextTable>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::help {

namespace {

constexpr int kPictureWidth = 680;
constexpr int kIconSize = 24;

/// Draws icons and pictures from the program itself, sharp at the scale of the screen.
class ManualText : public QTextBrowser {
public:
    using QTextBrowser::QTextBrowser;

protected:
    QVariant loadResource(int type, const QUrl& name) override {
        if (type != QTextDocument::ImageResource) {
            return QTextBrowser::loadResource(type, name);
        }
        const qreal scale = devicePixelRatioF();
        const auto pixels = [scale](int size) { return qRound(size * scale); };
        QImage image;
        if (name.scheme() == QLatin1String("icon")) {
            image = icons::RenderIcon(name.path(), icons::DesktopIconTheme(), pixels(kIconSize));
        } else {
            image = QImage(QStringLiteral(":/spark3d/ui/help/") + name.path())
                        .scaledToWidth(pixels(kPictureWidth), Qt::SmoothTransformation);
        }
        image.setDevicePixelRatio(scale);
        return QPixmap::fromImage(image);
    }
};

QPalette Colors(bool dark) {
    const QColor window = dark ? QColor(0x3b, 0x44, 0x53) : QColor(0xf5, 0xf5, 0xf5);
    const QColor page = dark ? QColor(0x2e, 0x36, 0x42) : QColor(0xff, 0xff, 0xff);
    const QColor text = dark ? QColor(0xf0, 0xf2, 0xf5) : QColor(0x2b, 0x2f, 0x36);
    const QColor accent = dark ? QColor(0x6c, 0xb2, 0xff) : QColor(0x06, 0x74, 0xb8);
    QPalette palette;
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::Button, window);
    palette.setColor(QPalette::Base, page);
    palette.setColor(QPalette::AlternateBase, window);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(role, text);
    }
    palette.setColor(QPalette::PlaceholderText, dark ? QColor(0xa9, 0xb2, 0xbe) : QColor(0x6b, 0x72, 0x7c));
    palette.setColor(QPalette::Link, accent);
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, dark ? QColor(0x10, 0x1a, 0x24) : QColor(0xff, 0xff, 0xff));
    return palette;
}

} // namespace

ManualWindow::ManualWindow() {
    setObjectName(QStringLiteral("manualWindow"));
    setWindowTitle(tr("SPARK3D User Manual"));
    setWindowIcon(icons::MakeIcon(QStringLiteral("help"), icons::IconTheme::DesktopLight));
    setAttribute(Qt::WA_QuitOnClose, false); // Closing the main window ends the program.
    setAttribute(Qt::WA_DeleteOnClose);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("manualSearch"));
    search_->setPlaceholderText(tr("Search the manual"));
    search_->setClearButtonEnabled(true);
    contents_ = new QTreeWidget(this);
    contents_->setObjectName(QStringLiteral("manualContents"));
    contents_->setHeaderHidden(true);
    contents_->setIndentation(14);
    contents_->setIconSize(QSize(18, 18));
    contents_->setStyleSheet(QStringLiteral("QTreeWidget::item { padding: 2px 0; }"));
    contents_->setFrameShape(QFrame::NoFrame);
    text_ = new ManualText(this);
    text_->setObjectName(QStringLiteral("manualText"));
    text_->setOpenLinks(false);
    text_->setFrameShape(QFrame::NoFrame);

    auto* side = new QWidget(this);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(8, 8, 8, 8);
    column->addWidget(search_);
    column->addWidget(contents_);
    auto* split = new QSplitter(this);
    split->addWidget(side);
    split->addWidget(text_);
    split->setStretchFactor(1, 1);
    split->setSizes({270, 760});
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(split);
    resize(1040, 760);

    connect(search_, &QLineEdit::textChanged, this, &ManualWindow::Filter);
    connect(search_, &QLineEdit::returnPressed, this, [this]() {
        // Prefer a topic with the text in its name to one that only mentions it.
        QTreeWidgetItem* first = nullptr;
        for (QTreeWidgetItemIterator it(contents_, QTreeWidgetItemIterator::NotHidden); *it; ++it) {
            if ((*it)->text(0).contains(search_->text().trimmed(), Qt::CaseInsensitive)) {
                first = *it;
                break;
            }
            if (!first && Manual::Instance().Find((*it)->data(0, Qt::UserRole).toString())->text.contains(search_->text().trimmed().toLower())) {
                first = *it;
            }
        }
        if (first) {
            GoTo(first->data(0, Qt::UserRole).toString());
        }
    });
    connect(contents_, &QTreeWidget::itemClicked, this,
            [this](const QTreeWidgetItem* item) { GoTo(item->data(0, Qt::UserRole).toString()); });
    connect(contents_, &QTreeWidget::itemActivated, this,
            [this](const QTreeWidgetItem* item) { GoTo(item->data(0, Qt::UserRole).toString()); });
    connect(text_, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) { GoTo(link.fragment()); });

    UpdateColors();
}

void ManualWindow::UpdateColors() {
    const auto theme = icons::DesktopIconTheme();
    setPalette(Colors(theme == icons::IconTheme::DesktopDark));
    for (auto* widget : findChildren<QWidget*>()) {
        widget->setPalette(palette());
    }
    FillContents();
    FillText();
    if (!current_.isEmpty()) {
        GoTo(current_);
    }
}

void ManualWindow::FillContents() {
    contents_->clear();
    QList<QTreeWidgetItem*> parents; // The last item at each level
    for (const auto& topic : Manual::Instance().Topics()) {
        if (topic.level == 1) {
            continue;
        }
        const qsizetype depth = topic.level - 2;
        while (parents.size() > depth) {
            parents.removeLast();
        }
        auto* item = parents.isEmpty() ? new QTreeWidgetItem(contents_) : new QTreeWidgetItem(parents.last());
        // A chapter may go straight to its commands, one level deeper.
        while (parents.size() <= depth) {
            parents << item;
        }
        item->setText(0, topic.title);
        item->setData(0, Qt::UserRole, topic.ids.first());
        if (!topic.icon.isEmpty()) {
            item->setIcon(0, icons::MakeIcon(topic.icon, icons::DesktopIconTheme()));
        }
    }
    Filter(search_->text());
}

void ManualWindow::FillText() {
    auto* document = text_->document();
    QFont font = text_->font();
    font.setPointSizeF(10.5);
    document->setDefaultFont(font);
    document->setDocumentMargin(24);
    document->setMarkdown(Manual::Instance().Markdown());

    const QColor line = palette().color(QPalette::PlaceholderText);
    for (auto* frame : document->rootFrame()->childFrames()) {
        if (auto* table = qobject_cast<QTextTable*>(frame)) {
            auto format = table->format();
            format.setBorder(1);
            format.setBorderBrush(line);
            format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            format.setBorderCollapse(true);
            format.setCellPadding(6);
            format.setCellSpacing(0);
            table->setFormat(format);
        }
    }

    // Every heading becomes the target of the links to its topic. Commands show their icon.
    const auto& topics = Manual::Instance().Topics();
    qsizetype index = 0;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() == 0) {
            if (block.text() == QString(QChar::ObjectReplacementCharacter)) {
                auto format = block.blockFormat();
                format.setTopMargin(8);
                format.setBottomMargin(14);
                QTextCursor(block).setBlockFormat(format); // Room around a picture
            }
            continue;
        }
        if (index == topics.size()) {
            break;
        }
        const auto& topic = topics[index++];
        QTextCursor cursor(block);
        auto spacing = block.blockFormat();
        spacing.setTopMargin(topic.level == 1 ? 0 : 34 - 5 * topic.level);
        spacing.setBottomMargin(6);
        cursor.setBlockFormat(spacing);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        QTextCharFormat anchor;
        anchor.setAnchor(true);
        anchor.setAnchorNames(topic.ids);
        cursor.mergeCharFormat(anchor);
        if (!topic.icon.isEmpty()) {
            cursor.setPosition(block.position());
            QTextImageFormat image;
            image.setName(QStringLiteral("icon:") + topic.icon);
            image.setWidth(kIconSize);
            image.setHeight(kIconSize);
            image.setVerticalAlignment(QTextCharFormat::AlignMiddle);
            image.setAnchor(true);
            image.setAnchorNames(topic.ids);
            cursor.insertImage(image);
            cursor.insertText(QStringLiteral("  "), anchor);
        }
    }
    document->clearUndoRedoStacks();
}

void ManualWindow::GoTo(const QString& topicId) {
    const auto* topic = Manual::Instance().Find(topicId);
    if (!topic) {
        topic = Manual::Instance().Find(QStringLiteral("start"));
    }
    current_ = topic->ids.first();
    // The text is only laid out once the window has its size.
    QTimer::singleShot(0, this, [this, id = current_]() {
        if (id == QLatin1String("start")) {
            text_->verticalScrollBar()->setValue(0);
        } else {
            text_->scrollToAnchor(id); // Also makes sure that the text is laid out up to there
            const auto* layout = text_->document()->documentLayout();
            constexpr int kSpaceAbove = 12;
            for (auto block = text_->document()->begin(); block.isValid(); block = block.next()) {
                if (!block.begin().atEnd() && block.begin().fragment().charFormat().anchorNames().contains(id)) {
                    text_->verticalScrollBar()->setValue(
                        static_cast<int>(layout->blockBoundingRect(block).top()) - kSpaceAbove);
                    break;
                }
            }
        }
    });
    for (QTreeWidgetItemIterator it(contents_); *it; ++it) {
        if ((*it)->data(0, Qt::UserRole).toString() == current_) {
            contents_->setCurrentItem(*it);
            contents_->scrollToItem(*it);
            return;
        }
    }
    contents_->setCurrentItem(nullptr);
}

void ManualWindow::Filter(const QString& text) {
    const QString wanted = text.trimmed().toLower();
    // Children come after their parents, so going backwards decides about them first.
    QList<QTreeWidgetItem*> items;
    for (QTreeWidgetItemIterator it(contents_); *it; ++it) {
        items << *it;
    }
    std::reverse(items.begin(), items.end());
    for (auto* item : items) {
        bool show = wanted.isEmpty() ||
                    Manual::Instance().Find(item->data(0, Qt::UserRole).toString())->text.contains(wanted);
        for (int i = 0; i < item->childCount() && !show; ++i) {
            show = !item->child(i)->isHidden();
        }
        item->setHidden(!show);
        item->setExpanded(!wanted.isEmpty());
    }
}

ManualWindow* OpenManual(const QString& topicId) {
    static QPointer<ManualWindow> window;
    static icons::IconTheme colors{};
    if (!window) {
        window = new ManualWindow;
        colors = icons::DesktopIconTheme();
        // Without a parent, nobody else would delete it before the application goes.
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, window, [] { delete window; });
    } else if (colors != icons::DesktopIconTheme()) {
        colors = icons::DesktopIconTheme();
        window->UpdateColors();
    }
#if defined(Q_OS_ANDROID)
    window->showMaximized(); // The back button closes it.
#else
    window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    window->show();
#endif
    window->raise();
    window->activateWindow();
    window->GoTo(topicId);
    return window;
}

} // namespace spark3d::ui::help
