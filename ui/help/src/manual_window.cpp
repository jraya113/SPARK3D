#include "spark3d/ui/help/manual_window.hpp"

#include "help_colors.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"
#include "recorded_video.hpp"
#include "video_window.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPalette>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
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
constexpr int kNarrow = 600;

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
        const int width = window()->width() < kNarrow ? std::max(window()->width() - 72, 120) : kPictureWidth;
        QImage image;
        if (name.scheme() == QLatin1String("icon")) {
            image = icons::RenderIcon(name.path(), icons::DesktopIconTheme(), pixels(kIconSize));
        } else {
            image = QImage(QStringLiteral(":/spark3d/ui/help/") + name.path())
                        .scaledToWidth(pixels(width), Qt::SmoothTransformation);
        }
        image.setDevicePixelRatio(scale);
        return QPixmap::fromImage(image);
    }
};

} // namespace

ManualWindow::ManualWindow() {
    setObjectName(QStringLiteral("manualWindow"));
    setWindowTitle(tr("%1 User Manual").arg(ProgramName()));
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
    split_ = new QSplitter(this);
    split_->setObjectName(QStringLiteral("manualSplit"));
    split_->addWidget(side);
    split_->addWidget(text_);
    split_->setStretchFactor(1, 1);
    split_->setSizes({270, 760});
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(split_);
    resize(1040, 760);
#if defined(Q_OS_ANDROID)
    touch::ReadByFinger(*text_);
    touch::UseByFinger(*contents_);
#endif

    connect(search_, &QLineEdit::textChanged, this, &ManualWindow::Filter);
    connect(search_, &QLineEdit::returnPressed, this, [this]() {
        // Prefer a topic with the text in its name to one that only mentions it, and a command to an example of its use.
        QTreeWidgetItem* first = nullptr;
        QTreeWidgetItem* example = nullptr;
        for (QTreeWidgetItemIterator it(contents_, QTreeWidgetItemIterator::NotHidden); *it; ++it) {
            if ((*it)->data(0, Qt::UserRole).toString().startsWith(QLatin1String("example"))) {
                example = example ? example : *it;
                continue;
            }
            if ((*it)->text(0).contains(search_->text().trimmed(), Qt::CaseInsensitive)) {
                first = *it;
                break;
            }
            if (!first && Manual::Instance().Find((*it)->data(0, Qt::UserRole).toString())->text.contains(search_->text().trimmed().toLower())) {
                first = *it;
            }
        }
        first = first ? first : example;
        if (first) {
            GoTo(first->data(0, Qt::UserRole).toString());
        }
    });
    connect(contents_, &QTreeWidget::itemClicked, this,
            [this](const QTreeWidgetItem* item) { GoTo(item->data(0, Qt::UserRole).toString()); });
    connect(contents_, &QTreeWidget::itemActivated, this,
            [this](const QTreeWidgetItem* item) { GoTo(item->data(0, Qt::UserRole).toString()); });
    connect(text_, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
        if (link.scheme() == QLatin1String("https")) {
            QDesktopServices::openUrl(link);
        } else if (link.path().startsWith(QLatin1String("videos/"))) {
            PlayVideo(link.path());
        } else if (link.path().startsWith(QLatin1String("watch/"))) {
            OpenRecording(link.path().section(QLatin1Char('/'), 1));
        } else {
            GoTo(link.fragment());
        }
    });

    UpdateColors();
}

void ManualWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // On a phone, the contents are above the text, because both do not fit side by side.
    const auto now = width() < kNarrow ? Qt::Vertical : Qt::Horizontal;
    if (now != split_->orientation()) {
        split_->setOrientation(now);
        split_->setSizes(now == Qt::Vertical ? QList{height() / 3, height() * 2 / 3} : QList{270, width() - 270});
        FillText(); // The pictures get another size.
        GoTo(current_);
    }
}

void ManualWindow::UpdateColors() {
    const auto theme = icons::DesktopIconTheme();
    setPalette(WindowColors(theme == icons::IconTheme::DesktopDark));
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

    DrawTableLines(document, palette().color(QPalette::PlaceholderText));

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

void ManualWindow::PlayVideo(const QString& name) {
    delete findChild<VideoWindow*>(); // One at a time
    auto* video = new VideoWindow(name, this);
    video->setPalette(palette());
#if defined(Q_OS_ANDROID)
    video->showMaximized(); // The back button closes it.
#else
    video->show();
#endif
}

void ManualWindow::OpenRecording(const QString& number) {
    const auto video = FindRecordedVideo(number);
    if (!video) {
        return;
    }
    if (!video->address.isEmpty()) {
        QDesktopServices::openUrl(video->address);
        return;
    }
#if defined(Q_OS_ANDROID)
    QMessageBox::information(this, tr("Video"), tr("The video \"%1\" (%2) is not online yet. The steps in the text show the same.").arg(video->title, number));
#else
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop"));
    const QString key = QStringLiteral("manual/videoFolder");
    QString file = FindVideoFile(settings.value(key).toString(), number);
    if (file.isEmpty()) {
        QMessageBox ask(QMessageBox::Information, tr("Video"),
                        tr("The video \"%1\" (%2) is not online yet. If you have the folder with the videos, choose it. The steps in the text show the same.").arg(video->title, number),
                        QMessageBox::Cancel, this);
        ask.setObjectName(QStringLiteral("videoFolderQuestion"));
        const auto* choose = ask.addButton(tr("Choose Folder..."), QMessageBox::AcceptRole);
        ask.exec();
        if (ask.clickedButton() != choose) {
            return;
        }
        const QString folder = QFileDialog::getExistingDirectory(this, tr("Folder with the Videos"));
        if (folder.isEmpty()) {
            return;
        }
        file = FindVideoFile(folder, number);
        if (file.isEmpty()) {
            QMessageBox::information(this, tr("Video"), tr("This folder has no video with the number %1.").arg(number));
            return;
        }
        settings.setValue(key, folder);
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(file));
#endif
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
