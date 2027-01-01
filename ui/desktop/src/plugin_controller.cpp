#include "plugin_controller.hpp"

#include "addon_host.hpp"
#include "command_catalog.hpp"
#include "file_path.hpp"
#include "new_parts.hpp"
#include "parameter_dialog.hpp"
#include "plugin_panel.hpp"
#include "plugin_run.hpp"
#include "plugin_window.hpp"
#include "plugin_work.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_changes.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QPixmap>
#include <QProgressDialog>
#include <QTabWidget>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using services::plugins::Command;
using services::plugins::Place;
using services::plugins::Plugin;

const QString kOnSetting = QStringLiteral("addonsOn");
constexpr int kLargestIcon = 512; // Pixels

services::plugins::PluginFolder Copies() {
    return services::plugins::PluginFolder(ToPath(PluginController::Folder()));
}

QStringList PluginsOn() {
    return Settings().value(kOnSetting).toStringList();
}

/// How the setting names a plugin that is on. The kind belongs to it, because a yes to scripts is no yes to a program
/// that somebody put into the same folder later.
QString OnEntry(const std::string& id, bool hasProgram) {
    return QString::fromStdString(id) + (hasProgram ? QStringLiteral("*") : QString());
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
      page_(new RibbonPage(workspace.ribbon_,
                           {{DesktopWorkspace::tr("Manage"),
                             {MakeLargeButton(&workspace, {QStringLiteral("addonsButton"), DesktopWorkspace::tr("Add-On\nManager"), QStringLiteral("plugins"),
                                                           [this]() { ShowWindow(); }, DesktopWorkspace::tr("Adds add-ons, and switches them on and off")})}}})),
      host_(new AddonHost(workspace, this)) {
    setObjectName(QStringLiteral("pluginController"));
    workspace_.ribbon_->addTab(page_, DesktopWorkspace::tr("Addons"));
}

QString PluginController::Folder() {
    return QFileInfo(Settings().fileName()).absolutePath() + QStringLiteral("/Addons");
}

const Plugin* PluginController::Find(const std::string& id) const {
    const auto found = std::find_if(all_.begin(), all_.end(), [&](const auto& entry) { return entry.id == id; });
    return found != all_.end() && found->plugin ? &found->plugin.value : nullptr;
}

bool PluginController::IsOn(const std::string& id) const {
    const Plugin* plugin = Find(id);
    return plugin && PluginsOn().contains(OnEntry(id, plugin->HasProgram()));
}

void PluginController::SetOn(const std::string& id, bool on) {
    QStringList all = PluginsOn();
    all.removeAll(OnEntry(id, false));
    all.removeAll(OnEntry(id, true));
    if (const Plugin* plugin = Find(id); on && plugin) {
        all << OnEntry(id, plugin->HasProgram());
    } else {
        host_->Stop(id);
    }
    Settings().setValue(kOnSetting, all);
    ShowCommands();
    emit Changed();
}

kernel::Result<bool> PluginController::Add(const Plugin& plugin) {
    if (const Plugin* old = Find(plugin.id); old && old->isBuiltIn) {
        return kernel::Result<bool>::Failure("An add-on that comes with Spark Designer has the same ID, " + plugin.id);
    }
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

kernel::Result<std::string> PluginController::MakeNew(const std::string& name) {
    using Out = kernel::Result<std::string>;
    const auto plugin = services::plugins::NewPlugin(name);
    if (!plugin) {
        return Out::Failure(plugin.error);
    }
    if (std::any_of(all_.begin(), all_.end(), [&](const auto& entry) { return entry.id == plugin.value.id; })) {
        return Out::Failure("There is an add-on with this name already");
    }
    if (const auto added = Add(plugin.value); !added) {
        return Out::Failure(added.error);
    }
    SetOn(plugin.value.id, true);
    return Out::Success(plugin.value.id);
}

void PluginController::Refresh() {
    all_ = BundledPlugins();
    const auto bundled = static_cast<std::ptrdiff_t>(all_.size());
    for (auto& entry : Copies().All()) {
        if (std::none_of(all_.begin(), all_.begin() + bundled, [&](const auto& other) { return other.id == entry.id; })) {
            all_.push_back(std::move(entry));
        }
    }
    ShowCommands();
    emit Changed();
}

QWidget* PluginController::ButtonFor(const Plugin& plugin, const Command& command) {
    const QString id = CommandId(plugin, command);
    const QString icon = command.iconName.empty() ? QStringLiteral("plugins") : QString::fromStdString(command.iconName);
    auto* button = MakeLargeButton(&workspace_, {id, ButtonText(command.title), icon,
                                                 [this, plugin = plugin.id, command = command.id]() { Run(plugin, command); },
                                                 PlainText(command.tip)});
    UseOwnIcon(button, command.icon);
    workspace_.catalog_->Add({id, PlainText(command.title), DesktopWorkspace::tr("Addons"), icon,
                              command.place == Place::Anywhere ? CommandPlace::Everywhere : CommandPlace::Model, {}});
    workspace_.commandControls_[id] = {button};
    shown_ << id;
    return button;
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
        const auto first = static_cast<std::ptrdiff_t>(groups.size());
        for (const auto& command : plugin.commands) {
            const QString caption = PlainText(command.group.empty() ? plugin.name : command.group);
            auto group = std::find_if(groups.begin() + first, groups.end(), [&](const auto& each) { return each.caption == caption; });
            if (group == groups.end()) {
                group = groups.insert(group, RibbonGroup{caption, {}});
            }
            group->items.push_back(ButtonFor(plugin, command));
        }
    }
    page_->SetPanels(groups, 1); // The one of the manager stays.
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

std::optional<Command> PluginController::ScriptOf(const std::string& plugin, const std::string& command) const {
    const Plugin* found = Find(plugin);
    return found && !found->HasProgram() ? CommandOf(plugin, command) : std::nullopt;
}

QString PluginController::WhyNotHere(Place place) const {
    const bool isModel = !workspace_.presentation_ && !workspace_.drawingFile_;
    if (place == Place::Assembly) {
        return isModel && workspace_.IsAssembly() ? QString() : tr("This command works in assemblies. Open or make one first.");
    }
    if (place == Place::Anywhere) {
        return isModel ? QString() : tr("This command works in parts and assemblies. Open one first.");
    }
    return isModel && !workspace_.IsAssembly() ? QString() : tr("This add-on works on parts. Open the part first.");
}

void PluginController::Run(const std::string& plugin, const std::string& command) {
    const auto wanted = CommandOf(plugin, command);
    if (!wanted || (workspace_.inSketch_ && !workspace_.OnFinishSketch())) {
        return;
    }
    if (const Plugin addon = *Find(plugin); addon.HasProgram()) { // A copy, because the add-on can lead to a new list
        host_->Run(addon, *wanted, Copies().ProgramOf(addon));
    } else if (const QString reason = workspace_.atHome_ ? tr("Open a part first.") : WhyNotHere(wanted->place); !reason.isEmpty()) {
        workspace_.Refuse(reason);
    } else if (!workspace_.IsAssembly() || workspace_.HasPlaceForParts()) {
        Ask(*wanted);
    }
}

void PluginController::Ask(const Command& command) {
    const QString title = PlainText(command.title);
    auto& session = workspace_.session_;
    const auto selected = workspace_.selectedItems_;
    PluginRun run(session, [&command, isAssembly = workspace_.IsAssembly()]() { return MakeWork(command, isAssembly); });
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
        bool fitsView = session.ListBodies().empty(); // The first shape in an empty document is seen whole.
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
            if (!result.ok || !view) {
                clear();
                return;
            }
            view->ShowPreview(document::PreviewOfChanges(session, run.Copy()));
            if (std::exchange(fitsView, false)) {
                view->FitAll();
            }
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
    if (const auto* builder = dynamic_cast<const BuilderWork*>(&run.Work()); builder && !builder->Parts().empty()) {
        PlaceParts(*builder, title);
        return;
    }
    const auto taken = workspace_.session_.Adopt(title.toStdString(), run.Copy());
    workspace_.Report(taken, tr("%1 has finished. Undo takes back all of it.").arg(title));
}

void PluginController::PlaceParts(const BuilderWork& work, const QString& title) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto saved = SaveParts(work, workspace_.documentPath_, workspace_.Unit());
    std::vector<std::string> names;
    for (const auto& file : saved.files) {
        names.push_back(document::ComponentFileName(ToPath(file)));
    }
    const auto placed = saved.error.empty() ? trade::PlaceParts(work.Design(), names, workspace_.components_, workspace_.session_)
                                            : document::CommandResult::Failure(title.toStdString(), saved.error);
    QGuiApplication::restoreOverrideCursor();
    if (!placed.ok) {
        RemoveParts(saved.files);
        workspace_.Refuse(QString::fromStdString(placed.error));
        return;
    }
    workspace_.Report(placed, tr("%1 has made %n part(s) and placed them. Undo takes them out of the assembly.", nullptr, static_cast<int>(names.size())).arg(title));
}

} // namespace spark3d::ui::desktop
