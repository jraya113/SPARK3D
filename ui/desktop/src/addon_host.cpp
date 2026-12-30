// Starting, running and stopping add-ons. The functions that they can call are in addon_functions.cpp.
#include "addon_host.hpp"

#include "parameter_dialog.hpp"
#include "plugin_panel.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QApplication>
#include <QDockWidget>
#include <QThread>
#include <QVersionNumber>

#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

using services::plugins::AddonLibrary;
using services::plugins::Command;
using services::plugins::Place;
using services::plugins::Plugin;

AddonHost::AddonHost(DesktopWorkspace& workspace, QObject* parent)
    : QObject(parent),
      workspace_(workspace),
      edit_(workspace.session_) {
    telling_.setSingleShot(true);
    telling_.setInterval(0); // Several changes in a row are told once.
    connect(&telling_, &QTimer::timeout, this, &AddonHost::TellChanges);
    connect(&workspace_, &DesktopWorkspace::DocumentMutated, this, [this]() {
        documentChanged_ = true;
        telling_.start();
    });
    connect(&workspace_, &DesktopWorkspace::DocumentTitleChanged, this, [this]() { // Another document can be in front.
        documentChanged_ = true;
        telling_.start();
    });
    connect(&workspace_, &DesktopWorkspace::SelectionShown, this, [this]() {
        selectionChanged_ = true;
        telling_.start();
    });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        while (!running_.empty()) {
            Stop(running_.begin()->first);
        }
    });
}

AddonHost::~AddonHost() {
    ending_ = true;
    while (!running_.empty()) {
        Stop(running_.begin()->first);
    }
}

QString AddonHost::WhyNotWithQt(const std::string& version) {
    const auto built = QVersionNumber::fromString(QString::fromStdString(version));
    const auto here = QVersionNumber::fromString(QString::fromLatin1(qVersion()));
    // Qt keeps working for libraries that were built with an earlier version of the same generation.
    return version.empty() || (built.majorVersion() == here.majorVersion() && built.minorVersion() <= here.minorVersion())
               ? QString()
               : tr("It was built with Qt %1, and this SPARK3D has Qt %2. Its author has to build it again.").arg(PlainText(version), here.toString());
}

QString AddonHost::WhyNoModel() const {
    return workspace_.atHome_ || workspace_.presentation_ || workspace_.drawingFile_ ? tr("Open a part or an assembly first.") : QString();
}

QString AddonHost::WhyBusy() const {
    return workspace_.inSketch_ || ParameterDialog::Current() || !workspace_.session_.EditedFeatureId().empty()
               ? tr("Finish the open sketch or command first.")
               : QString();
}

QString AddonHost::WhyNotHere(const Command& command) const {
    if (runs_) {
        return tr("Another add-on is still working.");
    }
    if (command.place == Place::Anywhere) {
        return {};
    }
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return reason;
    }
    if (command.place == Place::Part && workspace_.IsAssembly()) {
        return tr("This command works on parts. Open the part first.");
    }
    return command.place == Place::Assembly && !workspace_.IsAssembly() ? tr("This command works on assemblies. Open an assembly first.") : QString();
}

AddonHost::Running* AddonHost::Started(const Plugin& addon, const std::filesystem::path& library) {
    if (const auto found = running_.find(addon.id); found != running_.end()) {
        return found->second.get();
    }
    const auto refuse = [&](const QString& reason) -> Running* {
        workspace_.Refuse(tr("%1 could not start. %2").arg(PlainText(addon.name), reason));
        return nullptr;
    };
    if (addon.Library().empty()) {
        return refuse(tr("It has no version for this computer."));
    }
    if (const QString reason = WhyNotWithQt(addon.qt); !reason.isEmpty()) {
        return refuse(reason);
    }
    auto made = std::make_unique<Running>();
    made->host = this;
    made->addon = addon;
    made->functions = {sizeof(Spark3dHost), SPARK3D_ADDON_API, made.get(),
                       [](void* context, const char* function, const char* arguments, Spark3dTake take, void* to) {
                           const auto& from = *static_cast<const Running*>(context);
                           const auto answer = from.host->Call(from, function ? function : "", arguments ? arguments : "{}");
                           const std::string& text = answer ? answer.value : answer.error;
                           if (take) {
                               take(to, text.data(), text.size());
                           }
                           return answer ? 1 : 0;
                       },
                       [](void* context, const char* id, const char* title, void* widget) {
                           auto& from = *static_cast<Running*>(context);
                           return from.host->ShowPanel(from, QString::fromUtf8(id), QString::fromUtf8(title), static_cast<QWidget*>(widget)) ? 1 : 0;
                       },
                       static_cast<QWidget*>(&workspace_)};
    auto loaded = AddonLibrary::Load(library, made->functions);
    if (!loaded) {
        for (const auto& [id, panel] : made->panels) {
            delete panel;
        }
        return refuse(PlainText(loaded.error));
    }
    made->library = std::move(loaded.value);
    return (running_[addon.id] = std::move(made)).get();
}

void AddonHost::Run(const Plugin& addon, const Command& command, const std::filesystem::path& library) {
    if (const QString reason = WhyNotHere(command); !reason.isEmpty()) {
        workspace_.Refuse(reason);
        return;
    }
    std::string values = "{}";
    if (!command.fields.empty()) {
        const auto answers = Ask(command);
        if (!answers) {
            return;
        }
        values = answers->toStdString();
    }
    Running* const running = Started(addon, library);
    if (!running) {
        return;
    }
    const QString title = PlainText(command.title);
    workspace_.ClearError();
    if (WhyNoModel().isEmpty()) {
        edit_.Begin(command.title);
    }
    runs_ = true;
    const auto problem = running->library->Run(command.id, values);
    runs_ = false;
    if (documentChanged_ || selectionChanged_) {
        telling_.start();
    }
    if (!problem.empty()) {
        edit_.Cancel();
        workspace_.Refuse(PlainText(problem));
        return;
    }
    const bool changed = edit_.HasChanges();
    ShowDone(edit_.End(), changed, title);
}

void AddonHost::ShowDone(const document::CommandResult& result, bool changed, const QString& title) {
    if (changed) { // Otherwise the add-on has said itself what it did.
        workspace_.Report(result, tr("%1 has finished. Undo takes back all of it.").arg(title));
    }
}

void AddonHost::Stop(const std::string& id) {
    const auto found = running_.find(id);
    if (found == running_.end()) {
        return;
    }
    const auto running = std::move(found->second);
    running_.erase(found);
    for (const auto& [name, panel] : running->panels) {
        delete panel; // Before the add-on, whose code its content needs
    }
    if (!runs_) {
        edit_.Cancel(); // One that the add-on began and never ended
    }
}

void AddonHost::TellChanges() {
    if (runs_) {
        return; // Run tells them when it is done.
    }
    const bool document = std::exchange(documentChanged_, false);
    const bool selection = std::exchange(selectionChanged_, false);
    std::vector<std::shared_ptr<AddonLibrary>> all; // What they do can stop one.
    for (const auto& [id, running] : running_) {
        all.push_back(running->library);
    }
    for (const auto& library : all) {
        if (document) {
            library->Changed("document");
        }
        if (selection) {
            library->Changed("selection");
        }
    }
}

bool AddonHost::ShowPanel(Running& from, const QString& id, const QString& title, QWidget* widget) {
    if (ending_ || QThread::currentThread() != thread() || from.addon.qt.empty()) {
        return false;
    }
    auto& dock = from.panels[id];
    if (!dock) {
        if (!widget) {
            return false;
        }
        dock = new QDockWidget(&workspace_);
        dock->setObjectName(QStringLiteral("addon.%1.%2").arg(QString::fromStdString(from.addon.id), id));
        dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        workspace_.addDockWidget(Qt::RightDockWidgetArea, dock);
    }
    if (widget && widget != dock->widget()) {
        if (auto* old = dock->widget()) {
            old->hide();
            old->deleteLater(); // A button in it may be what led here.
        }
        dock->setWidget(widget);
    }
    dock->setWindowTitle(title);
    dock->show();
    dock->raise();
    return true;
}

} // namespace spark3d::ui::desktop
