#pragma once

#include <QTimer>
#include <QWidget>

#include <map>

class QLabel;
class QPlainTextEdit;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace spark3d::ui::desktop {

class ChatText;

/// What the chat looks like. It knows nothing of models and tools.
class ChatPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ChatPanel(QWidget* parent);

    void Clear();
    void AddQuestion(const QString& text);
    /// The next piece of the answer, in Markdown
    void AddAnswer(const QString& piece);
    /// A small gray line, for example the progress of the model
    void AddNote(const QString& text);
    void AddProblem(const QString& text);
    void AddTool(const QString& id, const QString& text);
    /// `error` is empty when the tool has worked.
    void EndTool(const QString& id, const QString& error);
    /// Under the answer: takes back what it has changed.
    void OfferUndo();
    void WithdrawUndo();

    void SetBusy(bool busy);
    /// The service and the model, on the button of the settings
    void SetModel(const QString& text);
    /// What is selected in the model, and goes along with the next question
    void SetSelection(const QString& text);
    /// Puts a question back that was not answered, unless something else was typed since.
    void Refill(const QString& text);
    void FocusInput();

signals:
    void Asked(const QString& text);
    void StopPressed();
    void NewPressed();
    void SettingsPressed();
    void UndoPressed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QLabel* AddLine(const QString& text, const QString& style);
    void AddWidget(QWidget* widget);
    void ShowAnswer();
    void ShowWelcome();
    void Send();
    void ScrollDown();

    QToolButton* model_ = nullptr;
    QScrollArea* area_ = nullptr;
    QVBoxLayout* lines_ = nullptr;
    QLabel* selection_ = nullptr;
    QPlainTextEdit* input_ = nullptr;
    QToolButton* send_ = nullptr;
    QToolButton* undo_ = nullptr;
    QWidget* welcome_ = nullptr;
    ChatText* answer_ = nullptr; // The one that is being written
    QString written_;
    QTimer show_; // Many small pieces are shown together.
    std::map<QString, QLabel*> tools_;
    bool busy_ = false;
};

} // namespace spark3d::ui::desktop
