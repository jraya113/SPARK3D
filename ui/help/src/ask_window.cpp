#include "spark3d/ui/help/ask_window.hpp"

#include "help_colors.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_question.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::help {

namespace {

constexpr int kSilenceMs = 15000;

QPointer<QuestionListener>& Newest() {
    static QPointer<QuestionListener> listener;
    return listener;
}

/// The chapter that a section belongs to. Some commands have the same name in two of them.
QString ChapterOf(const Topic& topic) {
    constexpr int kChapterLevel = 2;
    QString chapter;
    for (const auto& each : Manual::Instance().Topics()) {
        if (each.level == kChapterLevel) {
            chapter = each.title;
        }
        if (&each == &topic) {
            break;
        }
    }
    return chapter;
}

} // namespace

QuestionListener::QuestionListener(QObject* parent) : QObject(parent) {
    Newest() = this;
}

QuestionListener* QuestionListener::Current() {
    return Newest();
}

void AskWindow::ConnectListener() {
    if (auto* listener = QuestionListener::Current()) {
        connect(listener, &QuestionListener::Level, this, [this](double level, bool speaking) {
            // Speech is quiet in numbers, so the bar shows decibels.
            level_->setValue(static_cast<int>(std::clamp(100.0 + 40.0 * std::log10(std::max(level, 1e-5)), 0.0, 100.0)));
            if (listening_ && speaking) {
                silence_->start();
                message_->setText(tr("Hearing you..."));
            }
        });
        connect(listener, &QuestionListener::Thinking, this, [this]() {
            waiting_ = true;
            Listen(false); // One question at a time
            message_->setText(tr("One moment..."));
        });
        connect(listener, &QuestionListener::Heard, this, [this](const QString& text) {
            if (!waiting_) {
                return;
            }
            waiting_ = false;
            // The recognizer writes noises in brackets.
            static const QRegularExpression kNoise(QStringLiteral("\\[[^\\]]*\\]|\\([^)]*\\)"));
            const QString words = QString(text).remove(kNoise).trimmed();
            if (words.isEmpty()) {
                message_->setText(tr("That was not clear. Click Ask to try again."));
                return;
            }
            question_->setText(words);
            Answer(words);
        });
        connect(listener, &QuestionListener::Failed, this, [this](const QString& error) {
            waiting_ = false;
            message_->setText(error);
        });
    } else {
        listen_->hide();
        level_->hide();
    }
}

AskWindow::AskWindow(QWidget* parent) : QWidget(parent, Qt::Tool) {
    setObjectName(QStringLiteral("askWindow"));
    setWindowTitle(tr("Ask the Manual"));
    setAttribute(Qt::WA_QuitOnClose, false);
    resize(460, 440);

    listen_ = new QPushButton(this);
    listen_->setObjectName(QStringLiteral("askListen"));
    listen_->setCheckable(true);
    listen_->setAutoDefault(false);
    level_ = new QProgressBar(this);
    level_->setObjectName(QStringLiteral("askLevel"));
    level_->setRange(0, 100);
    level_->setTextVisible(false);
    level_->setFixedSize(80, 8);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("askMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    question_ = new QLineEdit(this);
    question_->setObjectName(QStringLiteral("askQuestion"));
    question_->setPlaceholderText(tr("Or type a question and press Enter"));
    text_ = new QTextBrowser(this);
    text_->setObjectName(QStringLiteral("askAnswer"));
    text_->setOpenLinks(false);
#if defined(Q_OS_ANDROID)
    touch::ReadByFinger(*text_);
#endif
    others_ = new QLabel(this);
    others_->setObjectName(QStringLiteral("askOthers"));
    others_->setTextFormat(Qt::RichText);
    others_->setWordWrap(true);
    others_->hide();
    open_ = new QPushButton(tr("Open in the Manual"), this);
    open_->setObjectName(QStringLiteral("askOpen"));
    open_->setAutoDefault(false);

    auto* top = new QHBoxLayout();
    top->addWidget(listen_);
    top->addWidget(level_);
    top->addWidget(message_, 1);
    auto* bottom = new QHBoxLayout();
    bottom->addWidget(others_, 1);
    bottom->addWidget(open_, 0, Qt::AlignRight);
    auto* column = new QVBoxLayout(this);
    column->addLayout(top);
    column->addWidget(question_);
    column->addWidget(text_, 1);
    column->addLayout(bottom);

    silence_ = new QTimer(this);
    silence_->setSingleShot(true);
    silence_->setInterval(kSilenceMs);
    connect(silence_, &QTimer::timeout, this, [this]() {
        Listen(false);
        message_->setText(tr("Nothing was heard. Click Ask to try again."));
    });
    connect(listen_, &QPushButton::clicked, this, &AskWindow::Listen);
    connect(question_, &QLineEdit::returnPressed, this, [this]() {
        Listen(false);
        waiting_ = false; // The typed question counts, not one that is still being recognized.
        Answer(question_->text());
    });
    connect(open_, &QPushButton::clicked, this, [this]() { OpenManual(current_); });
    connect(others_, &QLabel::linkActivated, this, [this](const QString& id) {
        ShowTopic(id);
        others_->hide();
    });
    connect(text_, &QTextBrowser::anchorClicked, this, [](const QUrl& link) {
        if (link.scheme() == QLatin1String("https")) {
            QDesktopServices::openUrl(link);
        } else if (!link.fragment().isEmpty()) {
            OpenManual(link.fragment());
        }
    });

    ConnectListener();
    Listen(false);
    UpdateColors();
}

void AskWindow::hideEvent(QHideEvent* event) {
    Listen(false); // Never listen unseen.
    waiting_ = false;
    QWidget::hideEvent(event);
}

void AskWindow::SetAbout(const QString& topicId) {
    const auto* topic = Manual::Instance().Find(topicId);
    about_ = topic ? topic->ids.first() : QString();
    waiting_ = false;
    question_->clear();
    UpdateColors();
    ShowTopic(about_);
    ShowOthers({});
}

void AskWindow::Listen(bool on) {
    auto* listener = QuestionListener::Current();
    QString error;
    if (on && listener) {
        waiting_ = false;
        error = listener->Start();
    } else if (listening_ && listener) {
        listener->Stop();
    }
    listening_ = on && listener && error.isEmpty();
    listen_->setChecked(listening_);
    listen_->setText(listening_ ? tr("Stop") : tr("Ask"));
    if (listening_) {
        silence_->start();
        const auto* topic = Manual::Instance().Find(about_);
        message_->setText(topic ? tr("Listening. Ask about %1 or anything else.").arg(topic->title) : tr("Listening. Ask your question."));
    } else {
        silence_->stop();
        level_->setValue(0);
        message_->setText(!error.isEmpty() ? error : waiting_ ? tr("One moment...") : listener ? tr("The microphone is off.") : QString());
    }
}

void AskWindow::Answer(const QString& question) {
    if (question.trimmed().isEmpty()) {
        return;
    }
    const auto answer = AnswerQuestion(question, about_);
    if (answer.openManual) {
        const QString id = answer.topic ? answer.topic->ids.first() : QString();
        hide();
        OpenManual(id);
        return;
    }
    if (!answer.topic) {
        ShowTopic({});
        ShowOthers({});
        message_->setText(tr("The manual has nothing that fits. Try other words, such as the name of the command."));
        return;
    }
    ShowTopic(answer.topic->ids.first());
    QStringList others;
    for (const auto* topic : answer.others) {
        others << topic->ids.first();
    }
    ShowOthers(others);
    message_->setText(tr("This is what the manual says."));
}

void AskWindow::ShowTopic(const QString& topicId) {
    const auto* topic = topicId.isEmpty() ? nullptr : Manual::Instance().Find(topicId);
    current_ = topic ? topic->ids.first() : QString();
    if (!topic) {
        text_->setMarkdown(tr("Ask how to do something, such as:\n\n- \"How do I round an edge?\"\n- \"How do I export to STL?\"\n- \"Open the manual at Extrude\""));
        return;
    }
    // Pictures and videos are in the manual. Here they would only be in the way.
    static const QRegularExpression kPicture(QStringLiteral("^!\\[.*$"), QRegularExpression::MultilineOption);
    QString body = topic->body;
    body.remove(kPicture);
    if (body.trimmed().isEmpty()) {
        body = tr("This chapter has several sections. Open it in the manual to see them.");
    }
    text_->setMarkdown(QStringLiteral("### %1\n\n%2").arg(topic->title, body));
    DrawTableLines(text_->document(), palette().color(QPalette::PlaceholderText));
    text_->verticalScrollBar()->setValue(0);
}

void AskWindow::ShowOthers(const QStringList& topicIds) {
    QStringList links;
    for (const auto& id : topicIds) {
        const auto* topic = Manual::Instance().Find(id);
        const QString chapter = ChapterOf(*topic);
        const QString name = chapter.isEmpty() || chapter == topic->title ? topic->title : tr("%1 (%2)").arg(topic->title, chapter);
        links << QStringLiteral("<a href=\"%1\">%2</a>").arg(id.toHtmlEscaped(), name.toHtmlEscaped());
    }
    others_->setText(tr("See also: %1").arg(links.join(QStringLiteral(", "))));
    others_->setVisible(!links.isEmpty());
}

void AskWindow::UpdateColors() {
    const auto theme = icons::DesktopIconTheme();
    setPalette(WindowColors(theme == icons::IconTheme::DesktopDark));
    for (auto* widget : findChildren<QWidget*>()) {
        widget->setPalette(palette());
    }
    listen_->setIcon(icons::MakeIcon(QStringLiteral("voice"), theme));
    open_->setIcon(icons::MakeIcon(QStringLiteral("help"), theme));
}

AskWindow* AskManual(const QString& topicId, QWidget* parent) {
    static QPointer<AskWindow> window;
    if (window && window->parentWidget() != parent) {
        window->hide(); // Turns the microphone off
        delete window;
    }
    if (!window) {
        window = new AskWindow(parent);
        if (parent) {
            // In the lower right corner, so that the model stays in sight.
            constexpr int kFromCorner = 40;
            window->move(parent->mapToGlobal(QPoint(std::max(0, parent->width() - window->width() - kFromCorner),
                                                    std::max(0, parent->height() - window->height() - 2 * kFromCorner))));
        }
    }
    window->SetAbout(topicId);
    window->show();
    window->raise();
    window->activateWindow();
    window->Listen(true);
    return window;
}

} // namespace spark3d::ui::help
