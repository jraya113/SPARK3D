#pragma once

#include <QString>
#include <QWidget>

class QLineEdit;
class QSplitter;
class QTextBrowser;
class QTreeWidget;

namespace spark3d::ui::help {

/// The user manual, with its contents and a search. It needs no internet connection.
class ManualWindow : public QWidget {
    Q_OBJECT
public:
    ManualWindow();

    /// Scrolls to a topic. An unknown id leads to the start.
    void GoTo(const QString& topicId);

    /// The first id of the topic shown last.
    [[nodiscard]] QString CurrentTopic() const { return current_; }

    /// Takes the colors of the current desktop theme.
    void UpdateColors();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void FillContents();
    void FillText();
    void Filter(const QString& text);
    void PlayVideo(const QString& name);
    /// Opens a video that is not built in, online or from the folder that the user chose.
    void OpenRecording(const QString& number);

    QLineEdit* search_ = nullptr;
    QSplitter* split_ = nullptr;
    QTreeWidget* contents_ = nullptr;
    QTextBrowser* text_ = nullptr;
    QString current_;
};

/// Shows the manual at a topic. There is one manual window, which is used again.
ManualWindow* OpenManual(const QString& topicId = {});

} // namespace spark3d::ui::help
