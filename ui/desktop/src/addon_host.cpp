// Starting, running and stopping add-ons. The functions that they can call are in addon_functions.cpp.
#include "addon_host.hpp"

#include "addon_panel.hpp"
#include "parameter_dialog.hpp"
#include "plugin_panel.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QApplication>
#include <QDockWidget>
#include <QEventLoop>
#include <QFileInfo>
#include <QProgressDialog>
#include <QStandardPaths>

#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using services::plugins::Command;
using services::plugins::Place;
using services::plugins::Plugin;

namespace {

constexpr int kMoment = 400; // Milliseconds, before a window says that an add-on is working

/// Where the program is that runs the file of an add-on, or an empty text when this computer has none.
QString Installed(const std::string& name) {
    QStringList names{QString::fromStdString(name)};
    if (name == "python") {
#ifdef Q_OS_WIN
        names = {QStringLiteral("py"), QStringLiteral("python"), QStringLiteral("python3")};
#else
        names = {QStringLiteral("python3"), QStringLiteral("python")};
#endif
    }
    for (const auto& each : names) {
        if (const QString found = QStandardPaths::findExecutable(each); !found.isEmpty()) {
            return found;
        }
    }
    return {};
}

} // namespace

AddonHost::AddonHost(DesktopWorkspace& workspace, QObject* parent)
    : QObject(parent),
      workspace_(workspace) {
    for (auto* timer : {&telling_, &answering_}) {
        timer->setSingleShot(true);
        timer->setInterval(0); // Several changes in a row are told once.
    }
    connect(&telling_, &QTimer::timeout, this, &AddonHost::TellChanges);
    connect(&answering_, &QTimer::timeout, this, &AddonHost::AnswerCalls);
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
    for (const auto& [id, running] : running_) { // The window is being closed, so its panels must not be used any more.
        running->isGone = true;
        running->process->End();
    }
}

QString AddonHost::WhyNotOnThisComputer(const Plugin& addon) {
    if (addon.Program().empty()) {
        return tr("It has no version for this computer.");
    }
    return addon.runsWith.empty() || !Installed(addon.runsWith).isEmpty()
               ? QString()
               : tr("It needs the program %1, which is not installed on this computer.").arg(PlainText(addon.runsWith));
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
    if (performing_) {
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

AddonHost::Shared AddonHost::Started(const Plugin& addon, const std::filesystem::path& program) {
    if (const auto found = running_.find(addon.id); found != running_.end()) {
        return found->second;
    }
    const auto refuse = [&](const QString& reason) {
        workspace_.Refuse(tr("%1 could not start. %2").arg(PlainText(addon.name), reason));
        return Shared();
    };
    if (const QString reason = WhyNotOnThisComputer(addon); !reason.isEmpty()) {
        return refuse(reason);
    }
    const auto made = std::make_shared<Running>(addon, workspace_.session_);
    made->process = new AddonProcess(this);
    const std::weak_ptr<Running> from = made;
    connect(made->process, &AddonProcess::Called, this, [this, from](const QJsonValue& id, const QString& function, const QJsonObject& arguments) {
        if (const auto running = from.lock()) {
            running->calls.push_back({id, function, arguments});
            answering_.start(); // Not here, because an answer can take a window that the person has to close first.
        }
    });
    connect(made->process, &AddonProcess::Ended, this, [this, from](const QString& problem) {
        if (const auto running = from.lock()) {
            Ended(running, problem);
        }
    });
    running_[addon.id] = made;
    const QString file = QString::fromStdU16String(program.u16string());
    const QString folder = QFileInfo(file).absolutePath();
    made->process->Start(addon.runsWith.empty() ? file : Installed(addon.runsWith), addon.runsWith.empty() ? QStringList() : QStringList{file}, folder);
    const QJsonObject about{{"api", services::plugins::kApi}, {"version", QCoreApplication::applicationVersion()}};
    if (const QString problem = WaitFor(made, QStringLiteral("start"), about, PlainText(addon.name)); !problem.isEmpty()) {
        Stop(addon.id);
        return refuse(problem);
    }
    return made;
}

void AddonHost::Run(const Plugin& addon, const Command& command, const std::filesystem::path& program) {
    if (const QString reason = WhyNotHere(command); !reason.isEmpty()) {
        workspace_.Refuse(reason);
        return;
    }
    QJsonObject values;
    if (!command.fields.empty()) {
        const auto answers = Ask(command);
        if (!answers) {
            return;
        }
        values = QJsonDocument::fromJson(answers->toUtf8()).object();
    }
    ClearMessages(); // Before the start, in which the add-on can show a message of its own
    if (const auto running = Started(addon, program)) {
        Perform(running, QStringLiteral("run"), {{"command", QString::fromStdString(command.id)}, {"values", values}}, PlainText(command.title));
    }
}

void AddonHost::ClearMessages() {
    workspace_.ClearError();
    emit workspace_.StatusMessage({});
}

void AddonHost::Perform(const Shared& running, const QString& method, const QJsonObject& what, const QString& title) {
    if (performing_) {
        workspace_.Refuse(tr("Another add-on is still working."));
        return;
    }
    if (WhyNoModel().isEmpty() && WhyBusy().isEmpty()) {
        running->edit.Begin(title.toStdString());
    }
    const QString problem = WaitFor(running, method, what, title);
    if (!problem.isEmpty()) {
        running->edit.Cancel();
        workspace_.Refuse(problem);
        return;
    }
    const bool changed = running->edit.HasChanges();
    ShowDone(running->edit.End(), changed, title);
}

QString AddonHost::WaitFor(const Shared& running, const QString& method, const QJsonObject& what, const QString& title) {
    if (running->isGone) {
        return tr("It could not be started.");
    }
    std::optional<QString> problem;
    bool isStopped = false;
    QEventLoop loop;
    performing_ = running;
    tellEnd_ = [&](const QString& reason) {
        problem = reason;
        loop.quit();
    };
    running->process->Ask(method, what, [this](const Answer& answer) {
        if (tellEnd_) {
            tellEnd_(answer ? QString() : PlainText(answer.error));
        }
    });
    QTimer::singleShot(kMoment, &loop, &QEventLoop::quit);
    if (!problem) {
        loop.exec(QEventLoop::ExcludeUserInputEvents); // The document stays unchanged meanwhile.
    }
    if (!problem) {
        QProgressDialog waiting(tr("%1 is working...").arg(title), tr("Stop"), 0, 0, &workspace_);
        waiting.setObjectName(QStringLiteral("addonWaiting"));
        waiting.setWindowModality(Qt::ApplicationModal);
        connect(&waiting, &QProgressDialog::canceled, running->process, [&isStopped, process = running->process]() {
            isStopped = true;
            process->Kill();
        });
        waiting_ = &waiting;
        waiting.show();
        loop.exec();
        disconnect(&waiting, nullptr, running->process, nullptr); // Closing the window cancels it too.
    }
    tellEnd_ = nullptr;
    performing_.reset();
    telling_.start(); // The changes that came meanwhile
    answering_.start(); // And the calls of the others
    return isStopped ? tr("Stopped. The document has not changed.") : problem.value_or(tr("It was stopped before it was done.")); // Nothing when SPARK3D ends
}

void AddonHost::ShowDone(const document::CommandResult& result, bool changed, const QString& title) {
    if (changed) { // Otherwise the add-on has said itself what it did.
        workspace_.Report(result, tr("%1 has finished. Undo takes back all of it.").arg(title));
    }
}

void AddonHost::Ended(const Shared& running, const QString& problem) {
    if (running->isGone) {
        return;
    }
    Forget(running);
    running->process->deleteLater();
    const QString text = problem.isEmpty()
                             ? QString()
                             : tr("%1 does not work any more. %2 Your document is as it was.").arg(PlainText(running->addon.name), PlainText(problem.toStdString()));
    if (performing_ == running && tellEnd_) {
        tellEnd_(text.isEmpty() ? tr("%1 has ended before it was done.").arg(PlainText(running->addon.name)) : text);
    } else if (!text.isEmpty()) {
        workspace_.Refuse(text);
    }
}

void AddonHost::Forget(const Shared& running) {
    running->isGone = true;
    running->calls.clear();
    running->edit.Cancel(); // One that the add-on began and never ended
    for (const auto& [name, panel] : running->panels) {
        if (panel) {
            panel->hide();
            panel->deleteLater(); // A button in it may be what led here.
        }
    }
    running->panels.clear();
    running_.erase(running->addon.id);
}

void AddonHost::Stop(const std::string& id) {
    const auto found = running_.find(id);
    if (found == running_.end()) {
        return;
    }
    const auto running = found->second;
    Forget(running);
    running->process->End();
    running->process->deleteLater();
    if (performing_ == running && tellEnd_) {
        tellEnd_(tr("It was stopped before it was done."));
    }
}

void AddonHost::TellChanges() {
    if (performing_) {
        return; // They are told when it is done.
    }
    const bool document = std::exchange(documentChanged_, false);
    const bool selection = std::exchange(selectionChanged_, false);
    for (const auto& [id, running] : running_) {
        if (document) {
            running->process->Tell(QStringLiteral("changed"), {{"what", "document"}});
            for (const auto& [name, dock] : running->panels) {
                if (auto* panel = dock ? qobject_cast<AddonPanel*>(dock->widget()) : nullptr) {
                    panel->SetUnit(document::UnitOf(workspace_.session_));
                }
            }
        }
        if (selection) {
            running->process->Tell(QStringLiteral("changed"), {{"what", "selection"}});
        }
    }
}

void AddonHost::AnswerCalls() {
    std::vector<Shared> all;
    for (const auto& [id, running] : running_) {
        all.push_back(running);
    }
    for (const auto& running : all) {
        // While one works for the person, the others wait, so that they do not change the document under it.
        while (!running->calls.empty() && !running->isAnswering && (!performing_ || performing_ == running)) {
            const Call call = std::move(running->calls.front());
            running->calls.pop_front();
            running->isAnswering = true;
            const auto answer = Do(*running, call);
            running->isAnswering = false;
            if (!running->isGone) {
                running->process->Reply(call.id, answer);
            }
        }
    }
}

} // namespace spark3d::ui::desktop
