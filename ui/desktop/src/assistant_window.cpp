#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assistant_badge.hpp"
#include "assistant_connection.hpp"
#include "assistant_files.hpp"
#include "assistant_folders.hpp"
#ifdef SPARK3D_HAS_MOTION
#include "assistant_motion.hpp"
#endif
#include "assistant_selection.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "assistant_studies.hpp"
#endif
#ifdef SPARK3D_HAS_PLUGINS
#include "assistant_plugins.hpp"
#include "plugin_controller.hpp"
#endif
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
        return tr("A sketch is open in SPARK3D. The person has to finish it first.");
    }
    if (ParameterDialog::Current() || QApplication::activeModalWidget() || !session_.EditedFeatureId().empty()) {
        return tr("A command or a window is open in SPARK3D. The person has to finish it first.");
    }
    return {};
}

AssistantConnection& DesktopWorkspace::Assistant() {
    if (!assistant_) {
        assistant_ = new AssistantConnection(session_, [this]() { return BusyReason(); }, this);
        assistant_->SetMoreTools([this](const AssistantConnection::Host& host) {
            auto tools = AssistantFiles::Tools(*this, host);
#ifdef SPARK3D_HAS_MOTION
            for (auto& tool : MotionTools(session_, [this](const std::string& body) { return MaterialOfBody(body).density; }, host)) {
                tools.push_back(std::move(tool));
            }
#endif
#ifdef SPARK3D_HAS_SIMULATION
            if (simulation_) {
                for (auto& tool : StudyTools(*simulation_, session_, host)) {
                    tools.push_back(std::move(tool));
                }
            }
#endif
            tools.push_back(SelectionTool([this]() { return selectedItems_; }, host.run));
#ifdef SPARK3D_HAS_PLUGINS
            for (auto& tool : PluginTools(*findChild<PluginController*>(QStringLiteral("pluginController")), host)) {
                tools.push_back(std::move(tool));
            }
#endif
            return tools;
        });
        assistant_->SetReadOnly(Settings().value(kReadOnlySetting, false).toBool());
        connect(assistant_, &AssistantConnection::DocumentChanged, this, [this]() {
            ClearError();
            emit DocumentMutated();
        });
        connect(assistant_, &AssistantConnection::StepsJoined, this, [this](std::uint64_t before, std::uint64_t after) {
            if (savedContentId_ == before) { // Saved as the last thing of the job
                savedContentId_ = after;
            }
        });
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

    auto* intro = new QLabel(tr("An AI program on this computer, such as Claude, can look at the open part, build features, "
                                "rebuild an imported part with a history, save and export files, and make drawings. It connects through the Model Context Protocol (MCP)."),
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
    auto* start = new QCheckBox(tr("Turn on when SPARK3D starts"), window);
    start->setObjectName(QStringLiteral("assistantStart"));
    start->setToolTip(tr("Every program on this computer can then work on the open part."));
    start->setChecked(Settings().value(kStartSetting, false).toBool());
    form->addRow(QString(), start);
    layout->addLayout(form);
    layout->addWidget(new AssistantFolders(window));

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
    auto* claude = new QPushButton(tr("Add to Claude..."), window);
    claude->setObjectName(QStringLiteral("assistantClaude"));
    claude->setAutoDefault(false);
    claude->setToolTip(tr("Installs the connection in the Claude desktop app"));
    const QString extension = QCoreApplication::applicationDirPath() + QStringLiteral("/SPARK3D.mcpb");
    claude->setVisible(QFileInfo::exists(extension));
    buttons->addWidget(claude);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    const auto update = [this, port, address, toggle, message]() {
        const bool on = assistant_->IsRunning();
        port->setEnabled(!on);
        toggle->setText(on ? tr("Turn Off") : tr("Turn On"));
        address->setText(QStringLiteral("http://localhost:%1/mcp").arg(port->value()));
        message->setStyleSheet({});
        message->setText(on ? tr("On. Click Add to Claude once for the Claude desktop app. For other AI programs, add the address as an MCP server of the type HTTP. The connection stays on when you close this window.")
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
    connect(start, &QCheckBox::toggled, window, [](bool on) { Settings().setValue(kStartSetting, on); });
    connect(claude, &QPushButton::clicked, window, [this, extension, toggle, message]() {
        if (!assistant_->IsRunning()) {
            toggle->click(); // Claude looks at the tools at once.
        }
        if (!assistant_->IsRunning()) {
            return;
        }
        message->setText(QDesktopServices::openUrl(QUrl::fromLocalFile(extension))
                             ? tr("Claude opens and asks whether to install SPARK3D. After that, tell Claude in a new chat what to build.")
                             : tr("The Claude desktop app was not found. Install it, or in its settings under Extensions choose this file: %1").arg(QDir::toNativeSeparators(extension)));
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

    update();
    window->show();
}

} // namespace spark3d::ui::desktop
