#pragma once

#include <QTextBrowser>

namespace spark3d::ui::desktop {

/// Text in Markdown that is as high as it needs to be. A model wrote it, perhaps misled by a file it has read, so
/// it loads no pictures, and links open only when they are clicked.
class ChatText final : public QTextBrowser {
    Q_OBJECT

public:
    explicit ChatText(QWidget* parent);
    void Show(const QString& markdown);

protected:
    QVariant loadResource(int type, const QUrl& name) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void Fit();
};

} // namespace spark3d::ui::desktop
