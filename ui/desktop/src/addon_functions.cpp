// The functions of SPARK3D that add-ons can call. The manual lists them under Addons.
#include "addon_host.hpp"

#include "addon_panel.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "plugin_panel.hpp"
#include "selection_json.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDockWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>

#include <algorithm>
#include <array>
#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

using services::automation::ModelApi;
using services::plugins::Command;

namespace {

using Answer = kernel::Result<std::string>;

Answer Done(const QJsonObject& answer = {}) {
    return Answer::Success(QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString());
}
Answer Failed(const QString& reason) {
    return Answer::Failure(reason.toStdString());
}

QJsonArray ToJson(const std::vector<std::string>& texts) {
    QJsonArray out;
    for (const auto& text : texts) {
        out.append(QString::fromStdString(text));
    }
    return out;
}

} // namespace

Answer AddonHost::Do(Running& from, const Call& call) {
    struct Function {
        const char* name;
        Answer (AddonHost::*run)(Running&, const QJsonObject&);
        bool opensWindow = false;
    };
    static constexpr std::array<Function, 13> kFunctions{{
        {"edit.begin", &AddonHost::BeginEdit},
        {"edit.end", &AddonHost::EndEdit},
        {"edit.cancel", &AddonHost::CancelEdit},
        {"document.info", &AddonHost::DocumentInfo},
        {"document.selection", &AddonHost::Selection},
        {"document.export", &AddonHost::Export, true},
        {"document.import", &AddonHost::Import, true},
        {"panel.show", &AddonHost::ShowPanel},
        {"panel.close", &AddonHost::ClosePanel},
        {"ui.status", &AddonHost::ShowStatus},
        {"ui.message", &AddonHost::ShowMessage, true},
        {"ui.ask", &AddonHost::AskFields, true},
        {"ui.choose_file", &AddonHost::ChooseFile, true},
    }};
    try {
        const std::string name = call.function.toStdString();
        if (constexpr std::string_view kModel = "model."; name.starts_with(kModel)) {
            return CallModel(from, name.substr(kModel.size()), call.arguments);
        }
        const auto found = std::find_if(kFunctions.begin(), kFunctions.end(), [&](const auto& each) { return name == each.name; });
        if (found == kFunctions.end()) {
            return Answer::Failure("Spark Designer has no function " + name);
        }
        // The window that says that the add-on is working would keep the person from answering another one.
        const QPointer<QProgressDialog> aside = found->opensWindow && waiting_ && waiting_->isVisible() ? waiting_ : nullptr;
        if (aside) {
            aside->hide();
        }
        auto answer = (this->*found->run)(from, call.arguments);
        if (aside && performing_) {
            aside->show();
        }
        return answer;
    } catch (const std::exception& problem) {
        return Answer::Failure(problem.what());
    }
}

Answer AddonHost::CallModel(Running& from, const std::string& command, const QJsonObject& arguments) {
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    const auto& all = ModelApi::Commands();
    const auto known = std::find_if(all.begin(), all.end(), [&](const auto& each) { return each.name == command; });
    const auto given = QJsonDocument(arguments).toJson(QJsonDocument::Compact).toStdString();
    const auto call = [&]() { return ModelApi(from.edit.Document()).Call(command, given); };
    return known != all.end() && known->changes ? Change(from, from.addon.name, call) : call();
}

Answer AddonHost::Change(Running& from, const std::string& title, const std::function<Answer()>& work) {
    if (from.edit.IsOpen()) {
        return work();
    }
    if (const QString reason = WhyBusy(); !reason.isEmpty()) {
        return Failed(reason);
    }
    from.edit.Begin(title);
    auto answer = work();
    if (!answer) {
        from.edit.Cancel();
        return answer;
    }
    const bool changed = from.edit.HasChanges();
    const auto ended = from.edit.End();
    ShowDone(ended, changed, PlainText(title));
    return ended.ok ? answer : Answer::Failure(ended.error);
}

Answer AddonHost::BeginEdit(Running& from, const QJsonObject& arguments) {
    if (from.edit.IsOpen()) {
        return Answer::Failure((performing_.get() == &from) ? "Everything that a command does is one undo step already" : "The last edit has not ended yet");
    }
    if (const QString reason = WhyNoModel().isEmpty() ? WhyBusy() : WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    const QString title = arguments["title"].toString();
    from.edit.Begin(title.isEmpty() ? tr("Add-On").toStdString() : title.toStdString());
    return Done();
}

Answer AddonHost::EndEdit(Running& from, const QJsonObject&) {
    if ((performing_.get() == &from) || !from.edit.IsOpen()) {
        return Answer::Failure("There is no edit to end");
    }
    const bool changed = from.edit.HasChanges();
    const auto ended = from.edit.End();
    if (changed) {
        workspace_.Report(ended, tr("%1 has changed the document. Undo takes back all of it.").arg(PlainText(from.addon.name)));
    }
    return ended.ok ? Done() : Answer::Failure(ended.error);
}

Answer AddonHost::CancelEdit(Running& from, const QJsonObject&) {
    if ((performing_.get() == &from) || !from.edit.IsOpen()) {
        return Answer::Failure("There is no edit to cancel");
    }
    from.edit.Cancel();
    return Done();
}

Answer AddonHost::DocumentInfo(Running& from, const QJsonObject&) {
    const char* const kind = workspace_.atHome_          ? "none"
                             : workspace_.drawingFile_   ? "drawing"
                             : workspace_.presentation_  ? "presentation"
                             : workspace_.IsAssembly()   ? "assembly"
                                                         : "part";
    const bool isInch = document::UnitOf(workspace_.session_) == document::LengthUnit::Inch;
    return Done({{"kind", kind},
                 {"name", workspace_.documentName_},
                 {"file", workspace_.documentPath_},
                 {"unit", isInch ? "in" : "mm"},
                 {"content", QString::number(from.edit.Document().ContentId())}}); // A text, because JSON numbers are too short for it
}

Answer AddonHost::Selection(Running&, const QJsonObject&) {
    return Done({{"selected", DescribeSelection(workspace_.selectedItems_)}});
}

Answer AddonHost::Export(Running& from, const QJsonObject& arguments) {
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    if (from.edit.HasChanges()) {
        return Answer::Failure("Export before the first change of a command, or in another command");
    }
    const QString file = arguments["file"].toString();
    if (!QDir::isAbsolutePath(file)) {
        return Answer::Failure("\"file\" has to be a whole path");
    }
    const auto all = workspace_.session_.ListBodies();
    std::vector<std::string> bodies;
    for (const auto& each : arguments["bodies"].toArray()) {
        const auto id = each.toString().toStdString();
        if (std::none_of(all.begin(), all.end(), [&](const auto& body) { return body.id == id; })) {
            return Answer::Failure("There is no body " + id);
        }
        bodies.push_back(id);
    }
    const auto written = workspace_.WriteBodies(file, bodies);
    return written ? Done({{"leftOut", ToJson(written.value)}}) : Answer::Failure(written.error);
}

Answer AddonHost::Import(Running& from, const QJsonObject& arguments) {
    const QString file = arguments["file"].toString();
    if (!QDir::isAbsolutePath(file)) {
        return Answer::Failure("\"file\" has to be a whole path");
    }
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    const auto parts = workspace_.ImportFile(file, &from.edit.Document());
    if (!parts || parts.value.features.empty()) {
        return Answer::Failure(parts ? "The import was canceled" : parts.error);
    }
    return Change(from, QFileInfo(file).fileName().toStdString(), [&]() {
        auto& session = from.edit.Document();
        const auto made = session.AddFeatures(parts.value.features);
        if (!made.ok) {
            return Answer::Failure(made.error);
        }
        const int leftOut = DesktopWorkspace::AddFileAnnotations(parts.value, made.affectedBodyIds, session);
        const auto looked = workspace_.AddFileLooks(parts.value, made.affectedBodyIds, session);
        return looked.ok ? Done({{"bodies", ToJson(made.affectedBodyIds)}, {"note", parts.value.note}, {"annotationsLeftOut", leftOut}})
                         : Answer::Failure(looked.error);
    });
}

Answer AddonHost::ShowStatus(Running&, const QJsonObject& arguments) {
    emit workspace_.StatusMessage(arguments["text"].toString());
    return Done();
}

Answer AddonHost::ShowMessage(Running&, const QJsonObject& arguments) {
    const QString kind = arguments["kind"].toString();
    const bool asks = kind == QLatin1String("question");
    QMessageBox box(asks                               ? QMessageBox::Question
                    : kind == QLatin1String("warning") ? QMessageBox::Warning
                                                       : QMessageBox::Information,
                    arguments["title"].toString(QStringLiteral("Spark Designer")), arguments["text"].toString(),
                    asks ? QMessageBox::Yes | QMessageBox::No : QMessageBox::Ok, &workspace_);
    box.setTextFormat(Qt::PlainText);
    return Done({{"yes", box.exec() == QMessageBox::Yes}});
}

Answer AddonHost::AskFields(Running&, const QJsonObject& arguments) {
    if (ParameterDialog::Current()) {
        return Failed(WhyBusy());
    }
    auto fields = services::plugins::ReadFields(QJsonDocument(arguments["fields"].toArray()).toJson(QJsonDocument::Compact).toStdString());
    if (!fields) {
        return Answer::Failure(fields.error);
    }
    Command questions;
    questions.title = arguments["title"].toString(QStringLiteral("Add-On")).toStdString();
    questions.fields = std::move(fields.value);
    const auto answers = Ask(questions);
    return Done({{"answers", answers ? QJsonValue(QJsonDocument::fromJson(answers->toUtf8()).object()) : QJsonValue()}});
}

std::optional<QString> AddonHost::Ask(const Command& questions) {
    const auto selected = workspace_.selectedItems_;
    ParameterDialog panel(PlainText(questions.title), &workspace_);
    panel.SetEvaluator(workspace_.FormulaEvaluator());
    PluginPanel fields(panel, questions);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    fields.Use(selected);
    const bool accepted = panel.Run();
    workspace_.ResetPicking();
    return accepted ? std::optional(fields.Answers()) : std::nullopt;
}

Answer AddonHost::ChooseFile(Running&, const QJsonObject& arguments) {
    const QString kind = arguments["kind"].toString(QStringLiteral("open"));
    const QString title = arguments["title"].toString();
    const QString name = arguments["name"].toString();
    const QString filter = arguments["filter"].toString();
    const QString file = kind == QLatin1String("save")     ? files::SaveFileName(&workspace_, title, name, filter)
                         : kind == QLatin1String("folder") ? files::ExistingDirectory(&workspace_, title, name)
                                                           : files::OpenFileName(&workspace_, title, name, filter);
    return Done({{"file", file}});
}

QDockWidget* AddonHost::NewPanel(Running& from, const QString& id) {
    auto* dock = new QDockWidget(&workspace_);
    dock->setObjectName(QStringLiteral("addon.%1.%2").arg(QString::fromStdString(from.addon.id), id));
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto* panel = new AddonPanel(workspace_.FormulaEvaluator(), document::UnitOf(workspace_.session_), dock);
    dock->setWidget(panel);
    workspace_.addDockWidget(Qt::RightDockWidgetArea, dock);
    connect(panel, &AddonPanel::Pressed, this, [this, id, addon = from.addon.id](const QString& button, const QJsonObject& values) {
        if (const auto found = running_.find(addon); found != running_.end()) {
            const auto running = found->second; // It can end meanwhile.
            ClearMessages();
            Perform(running, QStringLiteral("press"), {{"panel", id}, {"button", button}, {"values", values}}, PlainText(running->addon.name));
        }
    });
    return dock;
}

Answer AddonHost::ShowPanel(Running& from, const QJsonObject& arguments) {
    const QString id = arguments["id"].toString();
    if (!services::plugins::IsId(id.toStdString())) {
        return Answer::Failure("\"id\" may only have small letters, digits, - and _");
    }
    const auto known = from.panels.find(id);
    QDockWidget* dock = known != from.panels.end() ? known->second.data() : nullptr;
    const bool isNew = !dock;
    if (isNew) {
        if (!arguments["items"].isArray()) {
            return Answer::Failure("A new panel needs \"items\"");
        }
        dock = NewPanel(from, id);
    }
    if (const auto items = arguments["items"]; items.isArray()) {
        if (const QString problem = static_cast<AddonPanel*>(dock->widget())->Show(items.toArray()); !problem.isEmpty()) {
            if (isNew) {
                delete dock;
            }
            return Failed(problem);
        }
    }
    from.panels[id] = dock;
    if (isNew || arguments.contains("title")) {
        dock->setWindowTitle(arguments["title"].toString(PlainText(from.addon.name)));
    }
    if (isNew || !arguments["quietly"].toBool()) {
        dock->show();
        dock->raise();
    }
    return Done();
}

Answer AddonHost::ClosePanel(Running& from, const QJsonObject& arguments) {
    const auto found = from.panels.find(arguments["id"].toString());
    if (found == from.panels.end()) {
        return Answer::Failure("There is no such panel");
    }
    if (found->second) {
        found->second->hide();
        found->second->deleteLater(); // A button in it may be what led here.
    }
    from.panels.erase(found);
    return Done();
}

} // namespace spark3d::ui::desktop
