#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assistant_badge.hpp"
#include "assistant_connection.hpp"
#include "assistant_folders.hpp"
#include "assistant_tools.hpp"
#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "theme.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

namespace {

constexpr int kUsualPort = 8765;
constexpr int kMostLogLines = 1000;
const QString kPortSetting = QStringLiteral("assistantPort");
const QString kReadOnlySetting = QStringLiteral("assistantReadOnly");
const QString kStartSetting = QStringLiteral("assistantStart");

} // namespace

QString DesktopWorkspace::BusyReason() const {
    if (inSketch_) {
        return tr("A sketch is open in Spark Designer. The person has to finish it first.");
    }
    if (ParameterDialog::Current() || QApplication::activeModalWidget() || !session_.EditedFeatureId().empty()) {
        return tr("A command or a window is open in Spark Designer. The person has to finish it first.");
    }
    return {};
}

AssistantConnection& DesktopWorkspace::Assistant() {
    if (!assistant_) {
        assistant_ = AssistantTools::Connect(*this);
        assistant_->SetReadOnly(Settings().value(kReadOnlySetting, false).toBool());
        statusBar()->insertPermanentWidget(0, new AssistantBadge(*assistant_, statusBar()));
    }
    return *assistant_;
}

void DesktopWorkspace::StartAssistantWithProgram() {
    if (Settings().value(kStartSetting, false).toBool() && !Assistant().IsRunning()) {
        const int port = Settings().value(kPortSetting, kUsualPort).toInt();
        emit StatusMessage(Assistant().Start(port) ? tr("AI programs on this computer can work on the part. Manage > AI Assistant turns this off.")
                                                   : tr("AI programs cannot connect, because another program uses port %1. See Manage > AI Assistant.").arg(port));
    }
}

/// The window for the link with AI programs
class AssistantWindow final : public QObject {
public:
    AssistantWindow(DesktopWorkspace& workspace, QDialog* window, QVBoxLayout* layout)
        : QObject(window), workspace_(workspace), window_(window), layout_(layout) {}

    void Run();

private:
    void AddAddress();
    void AddButtons();
    void Update();
    void OnClaude(const QString& extension, QPushButton* toggle, QLabel* message);
    void OnToggle(QSpinBox* port, QLabel* message);

    DesktopWorkspace& workspace_;
    QDialog* window_;
    QVBoxLayout* layout_;
    QSpinBox* port_ = nullptr;
    QLineEdit* address_ = nullptr;
    QPushButton* copy_ = nullptr;
    QCheckBox* readOnly_ = nullptr;
    QCheckBox* start_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* toggle_ = nullptr;
    QPushButton* close_ = nullptr;
    QPushButton* claude_ = nullptr;
    QString extension_;
};

void AssistantWindow::Run() {
    auto* intro = new QLabel(
        DesktopWorkspace::tr(
            "An AI program on this computer, such as Claude, can look at the open part, build features, "
            "rebuild an imported part with a history, save and export files, and make drawings. It connects through the Model Context Protocol (MCP)."),
        window_);
    intro->setWordWrap(true);
    layout_->addWidget(intro);

    AddAddress();

    message_ = new QLabel(window_);
    message_->setObjectName(QStringLiteral("assistantMessage"));
    message_->setWordWrap(true);
    layout_->addWidget(message_);

    auto* log = new QPlainTextEdit(window_);
    log->setObjectName(QStringLiteral("assistantLog"));
    log->setReadOnly(true);
    log->setMaximumBlockCount(kMostLogLines);
    log->setPlaceholderText(DesktopWorkspace::tr("What the assistant does appears here."));
    layout_->addWidget(log, 1);

    AddButtons();

    QObject::connect(port_, &QSpinBox::valueChanged, window_, [this, port = port_]() {
        Settings().setValue(kPortSetting, port->value());
        Update();
    });
    QObject::connect(readOnly_, &QCheckBox::toggled, window_, [this](bool on) {
        Settings().setValue(kReadOnlySetting, on);
        workspace_.assistant_->SetReadOnly(on);
    });
    QObject::connect(start_, &QCheckBox::toggled, window_, [](bool on) { Settings().setValue(kStartSetting, on); });
    QObject::connect(
        claude_, &QPushButton::clicked, window_,
        [this, extension = extension_, toggle = toggle_, message = message_] { OnClaude(extension, toggle, message); });
    QObject::connect(copy_, &QPushButton::clicked, window_, [address = address_]() { QApplication::clipboard()->setText(address->text()); });
    QObject::connect(toggle_, &QPushButton::clicked, window_, [this, port = port_, message = message_] { OnToggle(port, message); });
    QObject::connect(workspace_.assistant_, &AssistantConnection::ToolUsed, window_, [log](const QString& tool, const QString& error) {
        const QString line = QTime::currentTime().toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ") + tool;
        log->appendPlainText(error.isEmpty() ? line : line + QStringLiteral(": ") + error);
    });
    QObject::connect(close_, &QPushButton::clicked, window_, &QDialog::close);

    Update();
    window_->show();
}

void AssistantWindow::AddAddress() {
    auto* form = new QFormLayout;
    port_ = new QSpinBox(window_);
    port_->setObjectName(QStringLiteral("assistantPort"));
    port_->setRange(1024, 65535);
    port_->setGroupSeparatorShown(false);
    port_->setValue(Settings().value(kPortSetting, kUsualPort).toInt());
    form->addRow(DesktopWorkspace::tr("Port"), port_);
    auto* addressRow = new QHBoxLayout;
    address_ = new QLineEdit(window_);
    address_->setObjectName(QStringLiteral("assistantAddress"));
    address_->setReadOnly(true);
    copy_ = new QPushButton(DesktopWorkspace::tr("Copy"), window_);
    copy_->setAutoDefault(false);
    addressRow->addWidget(address_, 1);
    addressRow->addWidget(copy_);
    form->addRow(DesktopWorkspace::tr("Address"), addressRow);
    readOnly_ = new QCheckBox(DesktopWorkspace::tr("Only look, change nothing"), window_);
    readOnly_->setObjectName(QStringLiteral("assistantReadOnly"));
    readOnly_->setChecked(Settings().value(kReadOnlySetting, false).toBool());
    form->addRow(QString(), readOnly_);
    start_ = new QCheckBox(DesktopWorkspace::tr("Turn on when Spark Designer starts"), window_);
    start_->setObjectName(QStringLiteral("assistantStart"));
    start_->setToolTip(DesktopWorkspace::tr("Every program on this computer can then work on the open part."));
    start_->setChecked(Settings().value(kStartSetting, false).toBool());
    form->addRow(QString(), start_);
    layout_->addLayout(form);
    layout_->addWidget(new AssistantFolders(window_));
}

void AssistantWindow::AddButtons() {
    auto* buttons = new QHBoxLayout;
    toggle_ = new QPushButton(window_);
    toggle_->setObjectName(QStringLiteral("assistantToggle"));
    close_ = new QPushButton(DesktopWorkspace::tr("Close"), window_);
    close_->setAutoDefault(false);
    buttons->addWidget(toggle_);
    claude_ = new QPushButton(DesktopWorkspace::tr("Add to Claude..."), window_);
    claude_->setObjectName(QStringLiteral("assistantClaude"));
    claude_->setAutoDefault(false);
    claude_->setToolTip(DesktopWorkspace::tr("Installs the connection in the Claude desktop app"));
    extension_ = QCoreApplication::applicationDirPath() + QStringLiteral("/Spark-Designer.mcpb");
    claude_->setVisible(QFileInfo::exists(extension_));
    buttons->addWidget(claude_);
    buttons->addStretch();
    buttons->addWidget(close_);
    layout_->addLayout(buttons);
}

void AssistantWindow::Update() {
    const bool on = workspace_.assistant_->IsRunning();
    port_->setEnabled(!on);
    toggle_->setText(on ? DesktopWorkspace::tr("Turn Off") : DesktopWorkspace::tr("Turn On"));
    address_->setText(QStringLiteral("http://localhost:%1/mcp").arg(port_->value()));
    message_->setStyleSheet({});
    message_->setText(
        on ? DesktopWorkspace::tr(
                 "On. Click Add to Claude once for the Claude desktop app. For other AI programs, add the address as an MCP server of the type HTTP. The connection stays on when you close this window.")
           : DesktopWorkspace::tr(
                 "Off. Only turn it on while you use it, because every program on this computer can then work on the open part."));
}

void AssistantWindow::OnClaude(const QString& extension, QPushButton* toggle, QLabel* message) {
    if (!workspace_.assistant_->IsRunning()) {
        toggle->click(); // Claude looks at the tools at once.
    }
    if (!workspace_.assistant_->IsRunning()) {
        return;
    }
    message->setText(
        QDesktopServices::openUrl(QUrl::fromLocalFile(extension))
            ? DesktopWorkspace::tr(
                  "Claude opens and asks whether to install Spark Designer. After that, tell Claude in a new chat what to build.")
            : DesktopWorkspace::tr(
                  "The Claude desktop app was not found. Install it, or in its settings under Extensions choose this file: %1")
                  .arg(QDir::toNativeSeparators(extension)));
}

void AssistantWindow::OnToggle(QSpinBox* port, QLabel* message) {
    if (workspace_.assistant_->IsRunning()) {
        workspace_.assistant_->Stop();
        Update();
        return;
    }
    const bool started = workspace_.assistant_->Start(port->value());
    Update();
    if (!started) {
        message->setStyleSheet(QStringLiteral("color: %1;").arg(CurrentTheme().error.name()));
        message->setText(DesktopWorkspace::tr("Another program uses port %1. Choose another number.").arg(port->value()));
    }
}

// The connection stays on when the window is closed.
void DesktopWorkspace::OnShowAssistant() {
    if (assistantWindow_) {
        assistantWindow_->show();
        assistantWindow_->raise();
        assistantWindow_->activateWindow();
        return;
    }
    Assistant();

    auto* window = new QDialog(this);
    assistantWindow_ = window;
    window->setObjectName(QStringLiteral("assistantDialog"));
    window->setWindowTitle(tr("AI Assistant"));
    window->resize(560, 640);
    auto* layout = new QVBoxLayout(window);
    (new AssistantWindow(*this, window, layout))->Run();
}

} // namespace spark3d::ui::desktop
