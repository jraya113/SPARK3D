#include "voice_control.hpp"

#include "spark3d/services/voice/speech_to_text.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#ifdef SPARK3D_HAS_MICROPHONE
#include "voice_listener.hpp"
#endif

#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostLogLines = 1000;

} // namespace

VoiceControl& DesktopWorkspace::Voice() {
    if (!voice_) {
        voice_ = new VoiceControl(*this);
    }
    return *voice_;
}

void DesktopWorkspace::OnShowVoice() {
    Voice().ShowWindow();
}

void DesktopWorkspace::BuildSpokenQuestions() {
    new SpokenQuestions(*this);
}

SpokenQuestions::SpokenQuestions(DesktopWorkspace& workspace) : QuestionListener(&workspace), workspace_(workspace) {}

QString SpokenQuestions::Start() {
    return workspace_.Voice().HearQuestion(*this);
}

void SpokenQuestions::Stop() {
    workspace_.Voice().StopQuestion();
}

VoiceControl::VoiceControl(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {
    connect(&workspace, &DesktopWorkspace::StatusMessage, this, [this](const QString& message) { status_ = message; });
    FindModel();
}

/// The speech model comes with the program, in the folder "speech" beside it.
void VoiceControl::FindModel() {
    const QDir folder(QCoreApplication::applicationDirPath() + QStringLiteral("/speech"));
    const auto files = folder.entryInfoList({QStringLiteral("ggml-*.bin")}, QDir::Files, QDir::Name);
    if (!files.isEmpty()) {
        model_ = std::filesystem::path(files.front().absoluteFilePath().toStdU16String());
    }
}

void VoiceControl::ShowWindow() {
    if (!window_) {
        BuildWindow();
    }
    window_->show();
    window_->raise();
    window_->activateWindow();
}

void VoiceControl::BuildWindow() {
    window_ = new QDialog(&workspace_);
    window_->setObjectName(QStringLiteral("voiceDialog"));
    window_->setWindowTitle(tr("Voice Control"));
    window_->resize(540, 340);
    // In the lower left corner, so that the part stays in sight.
    constexpr int kFromCorner = 40;
    window_->move(workspace_.mapToGlobal(QPoint(kFromCorner / 4, std::max(0, workspace_.height() - window_->height() - 2 * kFromCorner))));
    auto* layout = new QVBoxLayout(window_);

    auto* top = new QHBoxLayout;
    listen_ = new QPushButton(tr("Listen"), window_);
    listen_->setObjectName(QStringLiteral("voiceListen"));
    listen_->setCheckable(true);
    listen_->setAutoDefault(false);
    top->addWidget(listen_);
    level_ = new QProgressBar(window_);
    level_->setObjectName(QStringLiteral("voiceLevel"));
    level_->setRange(0, 100);
    level_->setTextVisible(false);
    level_->setFixedWidth(90);
    level_->setMaximumHeight(8);
    top->addWidget(level_);
    message_ = new QLabel(window_);
    message_->setObjectName(QStringLiteral("voiceMessage"));
    message_->setWordWrap(true);
    top->addWidget(message_, 1);
    layout->addLayout(top);

    auto* middle = new QHBoxLayout;
    log_ = new QPlainTextEdit(window_);
    log_->setObjectName(QStringLiteral("voiceLog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(kMostLogLines);
    log_->setPlaceholderText(tr("What was heard and done appears here."));
    middle->addWidget(log_, 3);
    auto* examples = new QTreeWidget(window_);
    examples->setObjectName(QStringLiteral("voiceExamples"));
    examples->setHeaderLabel(tr("What you can say"));
    examples->setToolTip(tr("Double-click an example to put it into the field below."));
    for (const auto& group : services::voice::ExamplesOfSpeech()) {
        auto* topic = new QTreeWidgetItem(examples, {QString::fromUtf8(group.topic)});
        for (const auto* example : group.examples) {
            new QTreeWidgetItem(topic, {QString::fromUtf8(example)});
        }
    }
    examples->expandAll();
    middle->addWidget(examples, 2);
    layout->addLayout(middle, 1);

    auto* bottom = new QHBoxLayout;
    words_ = new QLineEdit(window_);
    words_->setObjectName(QStringLiteral("voiceWords"));
    words_->setPlaceholderText(tr("Or type a command here and press Enter"));
    auto* run = new QPushButton(tr("Run"), window_);
    run->setObjectName(QStringLiteral("voiceRun"));
    run->setAutoDefault(false);
    auto* close = new QPushButton(tr("Close"), window_);
    close->setAutoDefault(false);
    bottom->addWidget(words_, 1);
    bottom->addWidget(run);
    bottom->addWidget(close);
    layout->addLayout(bottom);

    const auto obey = [this]() {
        const QString text = words_->text();
        words_->clear();
        Obey(text);
    };
    connect(words_, &QLineEdit::returnPressed, this, obey);
    connect(run, &QPushButton::clicked, this, obey);
    connect(examples, &QTreeWidget::itemDoubleClicked, this, [this](const QTreeWidgetItem* item) {
        if (item->parent()) {
            words_->setText(item->text(0));
            words_->setFocus();
        }
    });
    connect(close, &QPushButton::clicked, window_, &QDialog::close);
    connect(window_, &QDialog::finished, this, [this]() { SetListening(false); }); // Never listen unseen.
    connect(listen_, &QPushButton::toggled, this, &VoiceControl::SetListening);
    connect(this, &VoiceControl::Answered, log_, [this](const QString& heard, const QString& answer, bool done) {
        log_->appendPlainText(QStringLiteral("\u201C%1\u201D\n    %2 %3").arg(heard, done ? QStringLiteral("\u2713") : QStringLiteral("\u2717"), answer));
    });

    const bool canListen = CanListen();
    listen_->setEnabled(canListen);
    message_->setText(canListen ? tr("Click Listen and speak. The sound stays on this computer.")
                                : tr("This copy of the program has no speech model for this computer. You can type below, or dictate with the voice typing of your system."));
    words_->setFocus();
}

bool VoiceControl::CanListen() const {
#ifdef SPARK3D_HAS_MICROPHONE
    return services::voice::WhisperCppProvider(model_).IsAvailable();
#else
    return false;
#endif
}

SpokenQuestions* VoiceControl::QuestionsNow() const {
#ifdef SPARK3D_HAS_MICROPHONE
    return listener_ && questionRounds_.contains(listener_->Round()) ? questions_ : nullptr;
#else
    return nullptr;
#endif
}

void VoiceControl::MakeListener() {
#ifdef SPARK3D_HAS_MICROPHONE
    if (listener_) {
        return;
    }
    listener_ = new VoiceListener(model_, this);
    connect(listener_, &VoiceListener::Level, this, [this](double level, bool speaking) {
        if (auto* questions = QuestionsNow()) {
            emit questions->Level(level, speaking);
        } else if (window_) {
            // Speech is quiet in numbers, so the bar shows decibels.
            level_->setValue(static_cast<int>(std::clamp(100.0 + 2.0 * 20.0 * std::log10(std::max(level, 1e-5)), 0.0, 100.0)));
            if (listener_->IsListening() && speaking) {
                message_->setText(tr("Hearing you..."));
            }
        }
    });
    connect(listener_, &VoiceListener::Thinking, this, [this]() {
        if (auto* questions = QuestionsNow()) {
            emit questions->Thinking();
        } else if (window_) {
            message_->setText(tr("One moment..."));
        }
    });
    connect(listener_, &VoiceListener::Heard, this, [this](const QString& text, int round) {
        if (questionRounds_.contains(round)) {
            emit questions_->Heard(text);
            return;
        }
        if (window_) {
            message_->setText(listener_->IsListening() && !QuestionsNow() ? tr("Listening.") : tr("Not listening."));
        }
        Obey(text);
    });
    connect(listener_, &VoiceListener::Failed, this, [this](const QString& reason, int round) {
        if (questionRounds_.contains(round)) {
            emit questions_->Failed(reason);
        } else if (window_) {
            message_->setText(reason);
        }
    });
#endif
}

QString VoiceControl::HearQuestion(SpokenQuestions& questions) {
    if (!CanListen()) {
        return tr("This copy of the program has no speech model for this computer. Type the question below.");
    }
#ifdef SPARK3D_HAS_MICROPHONE
    SetListening(false); // One microphone, one listener
    MakeListener();
    listener_->Stop();
    questions_ = &questions;
    const QString error = listener_->Start();
    if (error.isEmpty()) {
        questionRounds_.insert(listener_->Round());
    }
    return error;
#else
    Q_UNUSED(questions);
    return {};
#endif
}

void VoiceControl::StopQuestion() {
#ifdef SPARK3D_HAS_MICROPHONE
    if (QuestionsNow()) {
        listener_->Stop();
    }
#endif
}

void VoiceControl::SetListening(bool on) {
    if (!window_) {
        return;
    }
    QString error;
#ifdef SPARK3D_HAS_MICROPHONE
    if (on) {
        MakeListener();
        listener_->Stop(); // It may be hearing a question.
        error = listener_->Start();
    } else if (listener_ && !QuestionsNow()) {
        listener_->Stop();
    }
#endif
    const bool listens = on && error.isEmpty();
    listen_->blockSignals(true);
    listen_->setChecked(listens);
    listen_->blockSignals(false);
    listen_->setText(listens ? tr("Stop Listening") : tr("Listen"));
    if (listen_->isEnabled()) {
        message_->setText(!error.isEmpty() ? error : listens ? tr("Listening.") : tr("Not listening."));
    }
}

} // namespace spark3d::ui::desktop
