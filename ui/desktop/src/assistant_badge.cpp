#include "assistant_badge.hpp"

#include "assistant_connection.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

#include <chrono>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kCalm = std::chrono::seconds(3);
constexpr qsizetype kLongestName = 30;

/// The program chose the name itself, so it must not fill the status bar.
QString Shortened(const QString& name) {
    const QString plain = name.simplified();
    return plain.size() > kLongestName ? plain.left(kLongestName - 1) + QChar(0x2026) : plain;
}

} // namespace

AssistantBadge::AssistantBadge(AssistantConnection& connection, QWidget* parent) : QWidget(parent), connection_(connection) {
    setObjectName(QStringLiteral("assistantBadge"));
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    text_ = new QLabel(this);
    text_->setObjectName(QStringLiteral("assistantBadgeText"));
    text_->setTextFormat(Qt::PlainText);
    layout->addWidget(text_);
    button_ = new QToolButton(this);
    button_->setObjectName(QStringLiteral("assistantStop"));
    button_->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(button_);

    calm_.setSingleShot(true);
    calm_.setInterval(kCalm);
    connect(&calm_, &QTimer::timeout, this, [this]() {
        isWorking_ = false;
        Update();
    });
    connect(button_, &QToolButton::clicked, this, [this]() {
        if (connection_.IsPaused()) {
            connection_.Continue();
        } else {
            connection_.Pause();
        }
    });
    connect(&connection_, &AssistantConnection::StateChanged, this, [this]() {
        if (!connection_.IsRunning()) {
            program_.clear();
            isWorking_ = false;
            calm_.stop();
        }
        Update();
    });
    connect(&connection_, &AssistantConnection::ProgramNamed, this, [this](const QString& name) {
        program_ = Shortened(name);
        Update();
    });
    connect(&connection_, &AssistantConnection::ToolStarted, this, [this]() {
        calm_.stop();
        isWorking_ = true;
        Update();
    });
    connect(&connection_, &AssistantConnection::ToolUsed, this, [this]() { calm_.start(); });
    Update();
}

void AssistantBadge::Update() {
    const bool isPaused = connection_.IsPaused();
    const QString program = program_.isEmpty() ? tr("AI program") : program_;
    text_->setText(isPaused     ? tr("%1: stopped").arg(program)
                   : isWorking_ ? tr("%1 is working").arg(program)
                                : tr("%1: ready").arg(program));
    text_->setToolTip(tr("AI programs on this computer can work on the open document. Manage > AI Assistant turns this off."));
    button_->setText(isPaused ? tr("Continue") : tr("Stop"));
    button_->setToolTip(isPaused ? tr("AI programs may change the document again")
                                 : tr("Ends what the AI program is doing. Until you click Continue, it can look but change nothing"));
    setVisible(connection_.IsRunning());
}

} // namespace spark3d::ui::desktop
