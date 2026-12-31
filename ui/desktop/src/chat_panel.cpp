#include "chat_panel.hpp"

#include "chat_text.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "theme.hpp"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <array>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kShowMs = 60;
constexpr int kInputLines = 4;
constexpr qsizetype kLongestError = 300;

constexpr std::array kExamples{
    QT_TRANSLATE_NOOP("ChatPanel", "Make a phone stand 80 mm wide that leans back 65 degrees"),
    QT_TRANSLATE_NOOP("ChatPanel", "Add four M4 holes to the selected face, 8 mm from its edges"),
    QT_TRANSLATE_NOOP("ChatPanel", "How heavy is this part, and what would make it lighter?")};

} // namespace

ChatPanel::ChatPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("chatPanel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);
    const auto button = [this](const char* name, const QString& text, const QString& tip) {
        auto* made = new QToolButton(this);
        made->setObjectName(QLatin1String(name));
        made->setText(text);
        made->setToolTip(tip);
        made->setAutoRaise(true);
        return made;
    };
    auto* top = new QHBoxLayout;
    model_ = button("chatSettingsButton", tr("Settings"), tr("The AI service, its model and your key"));
    model_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto* fresh = button("chatNew", tr("New Chat"), tr("Starts again. The model forgets what was said, the document stays as it is"));
    top->addWidget(model_, 1);
    top->addWidget(fresh);
    layout->addLayout(top);

    area_ = new QScrollArea(this);
    area_->setFrameShape(QFrame::NoFrame);
    area_->setWidgetResizable(true);
    area_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(area_);
    auto* outer = new QVBoxLayout(content);
    outer->setContentsMargins(0, 0, 0, 0);
    lines_ = new QVBoxLayout;
    lines_->setSpacing(4);
    outer->addLayout(lines_);
    outer->addStretch();
    area_->setWidget(content);
    layout->addWidget(area_, 1);

    selection_ = new QLabel(this);
    selection_->setObjectName(QStringLiteral("chatSelection"));
    selection_->setTextFormat(Qt::PlainText);
    selection_->hide();
    layout->addWidget(selection_);
    auto* bottom = new QHBoxLayout;
    input_ = new QPlainTextEdit(this);
    input_->setObjectName(QStringLiteral("chatInput"));
    input_->setPlaceholderText(tr("Say what to build or change"));
    input_->setTabChangesFocus(true);
    input_->setFixedHeight(input_->fontMetrics().lineSpacing() * kInputLines + 12);
    input_->installEventFilter(this);
    send_ = button("chatSend", tr("Send"), {});
    send_->setAutoRaise(false);
    bottom->addWidget(input_, 1);
    bottom->addWidget(send_, 0, Qt::AlignBottom);
    layout->addLayout(bottom);
    setMinimumWidth(260);

    show_.setSingleShot(true);
    show_.setInterval(kShowMs);
    connect(&show_, &QTimer::timeout, this, [this]() { ShowAnswer(); });
    connect(model_, &QToolButton::clicked, this, &ChatPanel::SettingsPressed);
    connect(fresh, &QToolButton::clicked, this, &ChatPanel::NewPressed);
    connect(send_, &QToolButton::clicked, this, [this]() {
        if (busy_) {
            emit StopPressed();
        } else {
            Send();
        }
    });
    SetBusy(false);
    ShowWelcome();
}

void ChatPanel::ShowWelcome() {
    welcome_ = new QWidget(this);
    auto* layout = new QVBoxLayout(welcome_);
    layout->setContentsMargins(0, 8, 0, 0);
    auto* text = new QLabel(tr("Say what you want in your own words. What the AI builds appears here as ordinary features that you can edit, and one Undo takes back all of it."), welcome_);
    text->setWordWrap(true);
    layout->addWidget(text);
    for (const char* example : kExamples) {
        auto* pick = new QToolButton(welcome_);
        pick->setText(tr(example));
        pick->setAutoRaise(true);
        pick->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        pick->setStyleSheet(QStringLiteral("text-align: left; padding: 4px;"));
        connect(pick, &QToolButton::clicked, this, [this, example]() {
            input_->setPlainText(tr(example));
            FocusInput();
        });
        layout->addWidget(pick);
    }
    lines_->addWidget(welcome_);
}

void ChatPanel::Clear() {
    show_.stop();
    answer_ = nullptr;
    undo_ = nullptr;
    welcome_ = nullptr;
    tools_.clear();
    written_.clear();
    while (auto* item = lines_->takeAt(0)) {
        item->widget()->deleteLater(); // One of them may be reporting a click.
        delete item;
    }
    ShowWelcome();
}

void ChatPanel::AddWidget(QWidget* widget) {
    if (welcome_) {
        std::exchange(welcome_, nullptr)->deleteLater();
    }
    lines_->addWidget(widget);
    ScrollDown();
}

QLabel* ChatPanel::AddLine(const QString& text, const QString& style) {
    if (answer_) { // What was written before this line is finished.
        show_.stop();
        ShowAnswer();
        answer_ = nullptr;
        written_.clear();
    }
    auto* line = new QLabel(text, this);
    line->setTextFormat(Qt::PlainText);
    line->setWordWrap(true);
    line->setTextInteractionFlags(Qt::TextSelectableByMouse);
    line->setStyleSheet(style);
    AddWidget(line);
    return line;
}

void ChatPanel::AddQuestion(const QString& text) {
    const auto& theme = CurrentTheme();
    AddLine(text, QStringLiteral("background: %1; color: %2; border-radius: 6px; padding: 6px; margin-top: 6px;").arg(theme.pressed.name(), theme.text.name()))
        ->setObjectName(QStringLiteral("chatQuestion"));
}

void ChatPanel::AddAnswer(const QString& piece) {
    if (!answer_) {
        answer_ = new ChatText(this);
        AddWidget(answer_);
    }
    written_ += piece;
    if (!show_.isActive()) {
        show_.start();
    }
}

void ChatPanel::ShowAnswer() {
    if (answer_) {
        answer_->Show(written_);
        ScrollDown();
    }
}

void ChatPanel::AddNote(const QString& text) {
    AddLine(text, QStringLiteral("color: %1;").arg(CurrentTheme().faintText.name()))->setObjectName(QStringLiteral("chatNote"));
}

void ChatPanel::AddProblem(const QString& text) {
    AddLine(text, QStringLiteral("color: %1;").arg(CurrentTheme().error.name()))->setObjectName(QStringLiteral("chatProblem"));
}

void ChatPanel::AddTool(const QString& id, const QString& text) {
    auto* line = AddLine(QStringLiteral("\u2026 ") + text, QStringLiteral("color: %1;").arg(CurrentTheme().faintText.name()));
    line->setObjectName(QStringLiteral("chatTool"));
    line->setProperty("what", text);
    tools_[id] = line;
}

void ChatPanel::EndTool(const QString& id, const QString& error) {
    const auto found = tools_.find(id);
    if (found == tools_.end()) {
        return;
    }
    const QString what = found->second->property("what").toString();
    found->second->setText(error.isEmpty() ? QStringLiteral("\u2713 ") + what : QStringLiteral("\u2717 ") + what + QStringLiteral(": ") + error.simplified().left(kLongestError));
    tools_.erase(found);
}

void ChatPanel::OfferUndo() {
    WithdrawUndo();
    undo_ = new QToolButton(this);
    undo_->setObjectName(QStringLiteral("chatUndo"));
    undo_->setText(tr("Undo All of This"));
    undo_->setToolTip(tr("Takes back everything that this answer has changed"));
    undo_->setIcon(MakeCadIcon(QStringLiteral("undo")));
    undo_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(undo_, &QToolButton::clicked, this, &ChatPanel::UndoPressed);
    AddWidget(undo_);
}

void ChatPanel::WithdrawUndo() {
    if (undo_) {
        undo_->hide();
        std::exchange(undo_, nullptr)->deleteLater();
    }
}

void ChatPanel::SetBusy(bool busy) {
    if (busy_ && !busy) {
        show_.stop();
        ShowAnswer();
        answer_ = nullptr;
        written_.clear();
        for (const auto& [id, line] : std::exchange(tools_, {})) {
            line->setText(QStringLiteral("\u2717 ") + tr("%1: stopped").arg(line->property("what").toString()));
        }
    }
    busy_ = busy;
    send_->setText(busy ? tr("Stop") : tr("Send"));
    send_->setToolTip(busy ? tr("Ends the answer. What is built already stays, as one step for undo") : tr("Enter sends too. Shift+Enter starts a new line"));
}

void ChatPanel::SetModel(const QString& text) {
    model_->setText(text);
}

void ChatPanel::SetSelection(const QString& text) {
    selection_->setText(text);
    selection_->setVisible(!text.isEmpty());
}

void ChatPanel::Refill(const QString& text) {
    if (input_->toPlainText().trimmed().isEmpty()) {
        input_->setPlainText(text);
    }
}

void ChatPanel::FocusInput() {
    input_->setFocus();
    input_->moveCursor(QTextCursor::End);
}

void ChatPanel::Send() {
    const QString text = input_->toPlainText().trimmed();
    if (busy_ || text.isEmpty()) {
        return;
    }
    input_->clear();
    emit Asked(text);
}

bool ChatPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == input_ && event->type() == QEvent::ShortcutOverride) {
        event->accept(); // Letters are words here, not commands.
        return true;
    }
    if (watched == input_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !key->modifiers().testFlag(Qt::ShiftModifier)) {
            Send();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// The new line has its height only after the layout has run.
void ChatPanel::ScrollDown() {
    auto* bar = area_->verticalScrollBar();
    if (bar->value() < bar->maximum() - bar->pageStep() / 4) {
        return; // The user reads something further up.
    }
    QTimer::singleShot(0, bar, [bar]() { bar->setValue(bar->maximum()); });
}

} // namespace spark3d::ui::desktop
