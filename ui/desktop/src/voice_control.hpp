#pragma once

#include "spark3d/services/voice/spoken_command.hpp"
#include "spark3d/ui/help/ask_window.hpp"

#include <QObject>
#include <QString>

#include <deque>
#include <filesystem>
#include <set>
#include <string>

class QDialog;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class VoiceListener;
class SpokenQuestions;

/// Builds the part from spoken or written words: the window with the microphone, and what each
/// command does.
class VoiceControl final : public QObject {
    Q_OBJECT

public:
    explicit VoiceControl(DesktopWorkspace& workspace);

    void ShowWindow();
    /// Carries out what a person said. The answers come one after another through Answered, as an
    /// open panel has to close first.
    void Obey(const QString& speech);
    /// Hears a question to the manual instead of commands. Returns why not, or an empty text.
    [[nodiscard]] QString HearQuestion(SpokenQuestions& questions);
    void StopQuestion();

signals:
    /// `heard` is one command, and `answer` says what was done or why not.
    void Answered(const QString& heard, const QString& answer, bool done);

private:
    friend class FeatureByVoice; // Adds a feature that the user said
    struct Answer {
        bool done = false;
        QString text;
    };
    using Command = services::voice::SpokenCommand;

    void Next();
    [[nodiscard]] Answer Run(const Command& command);
    [[nodiscard]] Answer StartSketch(const std::string& place);
    [[nodiscard]] Answer Draw(const std::string& shape);
    [[nodiscard]] Answer CloseShape();
    [[nodiscard]] Answer AddFeature(const std::string& fields);
    [[nodiscard]] Answer ChangeValue(const std::string& name, double value);
    [[nodiscard]] Answer Delete(const std::string& name);
    [[nodiscard]] Answer DeleteLast();
    [[nodiscard]] Answer Select(const std::string& side);
    [[nodiscard]] Answer Look(const std::string& view);
    /// Runs a command of the program that reports by itself.
    [[nodiscard]] Answer RunRegistered(const char* id);
    /// Clicks the button in the ribbon with this name.
    [[nodiscard]] Answer Press(const std::string& name);
    [[nodiscard]] Answer Call(const char* command, const std::string& arguments, const QString& success);

    /// The body that a command changes: the selected one, else the one that was worked on last.
    [[nodiscard]] std::string Body() const;
    [[nodiscard]] std::string FeatureCalled(const std::string& name) const;
    void FindModel();
    void SetListening(bool on);
    void MakeListener();
    [[nodiscard]] bool CanListen() const;
    /// Who asked for what the microphone gives now, or null for the window of the commands.
    [[nodiscard]] SpokenQuestions* QuestionsNow() const;
    void BuildWindow();

    DesktopWorkspace& workspace_;
    std::deque<Command> waiting_;
    QString status_; // What the program said last
    std::filesystem::path model_;

    QDialog* window_ = nullptr;
    VoiceListener* listener_ = nullptr; // Created when it first listens
    SpokenQuestions* questions_ = nullptr;
    std::set<int> questionRounds_; // Those of the listener that were for questions
    QPushButton* listen_ = nullptr;
    QLabel* message_ = nullptr;
    QProgressBar* level_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLineEdit* words_ = nullptr;
};

/// Lets the pop-ups of the icons use the microphone of the voice control.
class SpokenQuestions final : public help::QuestionListener {
    Q_OBJECT
public:
    explicit SpokenQuestions(DesktopWorkspace& workspace);

    [[nodiscard]] QString Start() override;
    void Stop() override;

private:
    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
