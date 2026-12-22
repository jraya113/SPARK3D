#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assistant_connection.hpp"
#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "theme.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTime>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

namespace {

constexpr int kUsualPort = 8765;
constexpr int kMostLogLines = 1000;
const QString kPortSetting = QStringLiteral("assistantPort");
const QString kReadOnlySetting = QStringLiteral("assistantReadOnly");

} // namespace

QString DesktopWorkspace::BusyReason() const {
    if (inSketch_) {
        return tr("A sketch is open in SPARK3D. The person has to finish it first.");
    }
    if (ParameterDialog::Current() || QApplication::activeModalWidget() || !session_.EditedFeatureId().empty()) {
        return tr("A command or a window is open in SPARK3D. The person has to finish it first.");
    }
    return {};
}

// The connection stays on when the window is closed, and is always off when the program starts.
void DesktopWorkspace::OnShowAssistant() {
    if (assistantWindow_) {
        assistantWindow_->show();
        assistantWindow_->raise();
        assistantWindow_->activateWindow();
        return;
    }
    assistant_ = new AssistantConnection(session_, [this]() { return BusyReason(); }, this);
    connect(assistant_, &AssistantConnection::DocumentChanged, this, [this]() {
        ClearError();
        emit DocumentMutated();
    });

    auto* window = new QDialog(this);
    assistantWindow_ = window;
    window->setObjectName(QStringLiteral("assistantDialog"));
    window->setWindowTitle(tr("AI Assistant"));
    window->resize(560, 520);
    auto* layout = new QVBoxLayout(window);

    auto* intro = new QLabel(tr("An AI program on this computer, such as Claude, can look at the open part, build features "
                                "and rebuild an imported part with a history. It connects through the Model Context Protocol (MCP)."),
                             window);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* form = new QFormLayout;
    auto* port = new QSpinBox(window);
    port->setObjectName(QStringLiteral("assistantPort"));
    port->setRange(1024, 65535);
    port->setGroupSeparatorShown(false);
    port->setValue(Settings().value(kPortSetting, kUsualPort).toInt());
    form->addRow(tr("Port"), port);
    auto* addressRow = new QHBoxLayout;
    auto* address = new QLineEdit(window);
    address->setObjectName(QStringLiteral("assistantAddress"));
    address->setReadOnly(true);
    auto* copy = new QPushButton(tr("Copy"), window);
    copy->setAutoDefault(false);
    addressRow->addWidget(address, 1);
    addressRow->addWidget(copy);
    form->addRow(tr("Address"), addressRow);
    auto* readOnly = new QCheckBox(tr("Only look, change nothing"), window);
    readOnly->setObjectName(QStringLiteral("assistantReadOnly"));
    readOnly->setChecked(Settings().value(kReadOnlySetting, false).toBool());
    form->addRow(QString(), readOnly);
    layout->addLayout(form);

    auto* message = new QLabel(window);
    message->setObjectName(QStringLiteral("assistantMessage"));
    message->setWordWrap(true);
    layout->addWidget(message);

    auto* log = new QPlainTextEdit(window);
    log->setObjectName(QStringLiteral("assistantLog"));
    log->setReadOnly(true);
    log->setMaximumBlockCount(kMostLogLines);
    log->setPlaceholderText(tr("What the assistant does appears here."));
    layout->addWidget(log, 1);

    auto* buttons = new QHBoxLayout;
    auto* toggle = new QPushButton(window);
    toggle->setObjectName(QStringLiteral("assistantToggle"));
    auto* close = new QPushButton(tr("Close"), window);
    close->setAutoDefault(false);
    buttons->addWidget(toggle);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    const auto update = [this, port, address, toggle, message]() {
        const bool on = assistant_->IsRunning();
        port->setEnabled(!on);
        toggle->setText(on ? tr("Turn Off") : tr("Turn On"));
        address->setText(QStringLiteral("http://localhost:%1/mcp").arg(port->value()));
        message->setStyleSheet({});
        message->setText(on ? tr("On. Add the address to your AI program as an MCP server of the type HTTP. The connection stays on when you close this window.")
                            : tr("Off. Only turn it on while you use it, because every program on this computer can then work on the open part."));
    };
    connect(port, &QSpinBox::valueChanged, window, [port, update]() {
        Settings().setValue(kPortSetting, port->value());
        update();
    });
    connect(readOnly, &QCheckBox::toggled, window, [this](bool on) {
        Settings().setValue(kReadOnlySetting, on);
        assistant_->SetReadOnly(on);
    });
    connect(copy, &QPushButton::clicked, window, [address]() { QApplication::clipboard()->setText(address->text()); });
    connect(toggle, &QPushButton::clicked, window, [this, port, message, update]() {
        if (assistant_->IsRunning()) {
            assistant_->Stop();
            update();
            return;
        }
        const bool started = assistant_->Start(port->value());
        update();
        if (!started) {
            message->setStyleSheet(QStringLiteral("color: %1;").arg(CurrentTheme().error.name()));
            message->setText(tr("Another program uses port %1. Choose another number.").arg(port->value()));
        }
    });
    connect(assistant_, &AssistantConnection::ToolUsed, window, [log](const QString& tool, const QString& error) {
        const QString line = QTime::currentTime().toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ") + tool;
        log->appendPlainText(error.isEmpty() ? line : line + QStringLiteral(": ") + error);
    });
    connect(close, &QPushButton::clicked, window, &QDialog::close);

    assistant_->SetReadOnly(readOnly->isChecked());
    update();
    window->show();
}

} // namespace spark3d::ui::desktop
