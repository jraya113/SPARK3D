#pragma once

#include <QObject>
#include <QString>
#include <QWidget>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTextBrowser;
class QTimer;

namespace spark3d::ui::help {

/// Hears questions to the manual. The program with a microphone makes one, and the newest one is used.
class QuestionListener : public QObject {
    Q_OBJECT
public:
    explicit QuestionListener(QObject* parent);

    /// Null where the program cannot listen, such as on a phone.
    [[nodiscard]] static QuestionListener* Current();

    /// Returns why it cannot listen, or an empty text.
    [[nodiscard]] virtual QString Start() = 0;
    virtual void Stop() = 0;

signals:
    /// Loudness from 0 to 1.
    void Level(double level, bool speaking);
    /// The question ended, and its words come soon.
    void Thinking();
    void Heard(const QString& text);
    void Failed(const QString& error);
};

/// Answers a spoken or typed question with the section of the manual that fits, or opens the manual.
/// The microphone is on for one question at a time.
class AskWindow : public QWidget {
    Q_OBJECT
public:
    explicit AskWindow(QWidget* parent);

    /// Says which command the person was looking at.
    void SetAbout(const QString& topicId);
    void Listen(bool on);
    void Answer(const QString& question);

    /// The first id of the section on show, or an empty string.
    [[nodiscard]] QString CurrentTopic() const { return current_; }
    [[nodiscard]] bool IsListening() const { return listening_; }

protected:
    void hideEvent(QHideEvent* event) override;

private:
    /// Takes questions from the microphone
    void ConnectListener();
    void ShowTopic(const QString& topicId);
    void ShowOthers(const QStringList& topicIds);
    void UpdateColors();

    QPushButton* listen_ = nullptr;
    QProgressBar* level_ = nullptr;
    QLabel* message_ = nullptr;
    QLineEdit* question_ = nullptr;
    QTextBrowser* text_ = nullptr;
    QLabel* others_ = nullptr;
    QPushButton* open_ = nullptr;
    QTimer* silence_ = nullptr; // Turns the microphone off when nobody speaks
    QString about_;
    QString current_;
    bool listening_ = false;
    bool waiting_ = false; // For the words of a question that ended
};

/// Opens the window and listens to a question about a topic. There is one window, which is used again.
AskWindow* AskManual(const QString& topicId, QWidget* parent);

} // namespace spark3d::ui::help
