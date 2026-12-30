#include "plugin_controller.hpp"

#include "command_catalog.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "plugin_panel.hpp"
#include "plugin_run.hpp"
#include "plugin_window.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/document/document_changes.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QEventLoop>
#include <QFileInfo>
#include <QLabel>
#include <QPixmap>
#include <QProgressDialog>
#include <QTabWidget>
#include <QTimer>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

using services::plugins::Command;
using services::plugins::Plugin;

const QString kOnSetting = QStringLiteral("pluginsOn");
constexpr int kLargestIcon = 512; // Pixels

services::plugins::PluginFolder Copies() {
    return services::plugins::PluginFolder(ToPath(PluginController::Folder()));
}

QStringList PluginsOn() {
    return Settings().value(kOnSetting).toStringList();
}

QString CommandId(const Plugin& plugin, const Command& command) {
    return QStringLiteral("plugin.%1.%2").arg(QString::fromStdString(plugin.id), QString::fromStdString(command.id));
}

/// An ampersand would underline the next letter.
QString ButtonText(const std::string& title) {
    return PlainText(title).replace(QLatin1Char('&'), QLatin1String("&&"));
}

void UseOwnIcon(QToolButton* button, const std::string& png) {
    QPixmap picture;
    if (!png.empty() && picture.loadFromData(reinterpret_cast<const uchar*>(png.data()), static_cast<uint>(png.size()), "PNG") && // Safe: bytes
        picture.width() <= kLargestIcon && picture.height() <= kLargestIcon) {
        button->setProperty("iconName", QString()); // So that another theme leaves it alone
        button->setIcon(picture);
    }
}

} // namespace

PluginController::PluginController(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace),
      page_(new RibbonPage(workspace.ribbon_, {})) {
    setObjectName(QStringLiteral("pluginController"));
    workspace_.ribbon_->addTab(page_, DesktopWorkspace::tr("Plugins"));
}

QString PluginController::Folder() {
    return QFileInfo(Settings().fileName()).absolutePath() + QStringLiteral("/Plugins");
}

const Plugin* PluginController::Find(const std::string& id) const {
    const auto found = std::find_if(all_.begin(), all_.end(), [&](const auto& entry) { return entry.id == id; });
    return found != all_.end() && found->plugin ? &found->plugin.value : nullptr;
}

bool PluginController::IsOn(const std::string& id) const {
    return Find(id) && PluginsOn().contains(QString::fromStdString(id));
}

void PluginController::SetOn(const std::string& id, bool on) {
    QStringList all = PluginsOn();
    all.removeAll(QString::fromStdString(id));
    if (on) {
        all << QString::fromStdString(id);
    }
    Settings().setValue(kOnSetting, all);
    ShowCommands();
    emit Changed();
}

kernel::Result<bool> PluginController::Add(const Plugin& plugin) {
    SetOn(plugin.id, false);
    auto added = Copies().Add(plugin);
    Refresh();
    return added;
}

kernel::Result<bool> PluginController::Remove(const std::string& id) {
    SetOn(id, false);
    auto removed = Copies().Remove(id);
    Refresh();
    return removed;
}

void PluginController::Refresh() {
    all_ = Copies().All();
    ShowCommands();
    emit Changed();
}

void PluginController::ShowCommands() {
    for (const auto& id : shown_) {
        workspace_.catalog_->Remove(id);
        workspace_.commandControls_[id].clear();
        if (const auto key = workspace_.keyActions_.find(id); key != workspace_.keyActions_.end()) {
            key->second->setShortcut({});
        }
    }
    shown_.clear();
    std::vector<RibbonGroup> groups;
    for (const auto& entry : all_) {
        if (!IsOn(entry.id)) {
            continue;
        }
        const Plugin& plugin = entry.plugin.value;
        RibbonGroup group{ButtonText(plugin.name), {}};
        for (const auto& command : plugin.commands) {
            const QString id = CommandId(plugin, command);
            auto* button = MakeLargeButton(&workspace_, {id, ButtonText(command.title), QStringLiteral("plugins"),
                                                         [this, plugin = plugin.id, command = command.id]() { Run(plugin, command); },
                                                         PlainText(command.tip)});
            UseOwnIcon(button, command.icon);
            group.items.push_back(button);
            workspace_.catalog_->Add({id, PlainText(command.title), DesktopWorkspace::tr("Plugins"), QStringLiteral("plugins"), CommandPlace::Model, {}});
            workspace_.commandControls_[id] = {button};
            shown_ << id;
        }
        groups.push_back(std::move(group));
    }
    page_->SetPanels(groups);
    workspace_.ApplyCustomization();
    workspace_.ShowUsableTabs();
}

void PluginController::ShowWindow() {
    Refresh();
    PluginWindow(*this, &workspace_).exec();
}

std::optional<Command> PluginController::CommandOf(const std::string& plugin, const std::string& command) const {
    if (!IsOn(plugin)) {
        return std::nullopt;
    }
    const auto& all = Find(plugin)->commands;
    const auto wanted = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == command; });
    return wanted == all.end() ? std::nullopt : std::optional(*wanted);
}

QString PluginController::WhyNotHere() const {
    return workspace_.IsAssembly() || workspace_.presentation_ || workspace_.drawingFile_ ? tr("Plugins work on parts. Open the part first.") : QString();
}

void PluginController::Run(const std::string& plugin, const std::string& command) {
    if (const QString reason = WhyNotHere(); !reason.isEmpty()) {
        workspace_.Refuse(reason);
    } else if (const auto wanted = CommandOf(plugin, command)) {
        Ask(*wanted);
    }
}

void PluginController::Ask(const Command& command) {
    const QString title = PlainText(command.title);
    auto& session = workspace_.session_;
    const auto selected = workspace_.selectedItems_;
    PluginRun run(session, QString::fromStdString(command.script));
    {
        ParameterDialog panel(title, &workspace_);
        panel.SetEvaluator(workspace_.FormulaEvaluator());
        PluginPanel questions(panel, command);
        panel.SetSection(ParameterDialog::Section::Output);
        auto* printed = panel.AddNote(QStringLiteral("pluginText"));
        printed->setTextFormat(Qt::PlainText);
        printed->hide();
        auto* view = workspace_.viewport_;
        const auto clear = [view]() {
            if (view) {
                view->ClearPreview();
            }
        };
        QTimer timer;
        timer.setSingleShot(true);
        timer.setInterval(150);
        connect(&timer, &QTimer::timeout, &panel, [&]() {
            if (panel.IsComplete()) {
                run.Start(questions.Answers());
            } else {
                run.Stop();
                panel.SetMessage({});
                clear();
            }
        });
        connect(&run, &PluginRun::Finished, &panel, [&]() {
            if (!run.IsDone(questions.Answers())) {
                return; // Other answers have come, or it was stopped.
            }
            const auto& result = run.Result();
            panel.SetMessage(result.ok ? QString() : PlainText(result.error.toStdString()));
            printed->setText(run.Printed().trimmed());
            printed->setVisible(!printed->text().isEmpty());
            result.ok && view ? view->ShowPreview(document::PreviewOfChanges(session, run.Copy())) : clear();
        });
        connect(&panel, &ParameterDialog::ValueChanged, &timer, qOverload<>(&QTimer::start));
        connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
        panel.SetCheck([&]() {
            timer.stop();
            return WaitFor(run, questions.Answers(), title);
        });
        questions.Use(selected);
        timer.start();
        const bool accepted = panel.Run();
        timer.stop();
        clear();
        workspace_.ResetPicking();
        if (!accepted) {
            return;
        }
    }
    TakeOver(run, title);
}

QString PluginController::WaitFor(PluginRun& run, const QString& answers, const QString& title) {
    if (!run.IsDone(answers)) {
        QProgressDialog waiting(tr("%1 is working...").arg(title), tr("Stop"), 0, 0, &workspace_);
        waiting.setObjectName(QStringLiteral("pluginWaiting"));
        waiting.setWindowModality(Qt::ApplicationModal);
        waiting.setMinimumDuration(400);
        connect(&waiting, &QProgressDialog::canceled, &run, &PluginRun::Stop);
        QEventLoop loop;
        connect(&run, &PluginRun::Finished, &loop, &QEventLoop::quit);
        run.Start(answers);
        if (run.IsRunning()) {
            waiting.setValue(0); // Lets the window appear when it takes longer.
            loop.exec();
        }
        disconnect(&waiting, nullptr, &run, nullptr); // Closing the window cancels it too.
    }
    const auto& result = run.Result();
    if (result.ok) {
        return {};
    }
    return result.stopped && !result.tookTooLong ? tr("Stopped. The part has not changed.") : PlainText(result.error.toStdString());
}

void PluginController::TakeOver(const PluginRun& run, const QString& title) {
    if (!run.HasChanges()) {
        emit workspace_.StatusMessage(tr("%1 has finished. The part is as it was.").arg(title));
        return;
    }
    const auto taken = workspace_.session_.Adopt(title.toStdString(), run.Copy());
    workspace_.Report(taken, tr("%1 has finished. Undo takes back all of it.").arg(title));
}

} // namespace spark3d::ui::desktop
