#include "chat_text.hpp"

#include <QDesktopServices>
#include <QTextDocument>
#include <QUrl>
#include <QWheelEvent>

#include <cmath>

namespace spark3d::ui::desktop {

ChatText::ChatText(QWidget* parent) : QTextBrowser(parent) {
    setObjectName(QStringLiteral("chatAnswer"));
    setFrameShape(QFrame::NoFrame);
    setStyleSheet(QStringLiteral("background: transparent;"));
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded); // Tables and code
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setOpenLinks(false);
    connect(this, &QTextBrowser::anchorClicked, this, [](const QUrl& link) {
        if (link.scheme() == QLatin1String("https")) {
            QDesktopServices::openUrl(link);
        }
    });
}

void ChatText::Show(const QString& markdown) {
    document()->setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
    Fit();
}

QVariant ChatText::loadResource(int /*type*/, const QUrl& /*name*/) {
    return {};
}

void ChatText::resizeEvent(QResizeEvent* event) {
    QTextBrowser::resizeEvent(event);
    Fit();
}

void ChatText::wheelEvent(QWheelEvent* event) {
    event->ignore(); // The whole chat scrolls.
}

void ChatText::Fit() {
    document()->setTextWidth(viewport()->width());
    const int height = static_cast<int>(std::ceil(document()->size().height())) + 2;
    if (height != this->height()) {
        setFixedHeight(height);
    }
}

} // namespace spark3d::ui::desktop
