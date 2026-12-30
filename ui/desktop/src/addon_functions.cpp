// The functions of SPARK3D that add-ons can call. The manual lists them under Addons.
#include "addon_host.hpp"

#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "plugin_panel.hpp"
#include "selection_json.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QThread>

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

Answer AddonHost::Call(const Running& from, const std::string& function, const std::string& arguments) {
    using Function = Answer (AddonHost::*)(const QJsonObject&);
    static constexpr std::array<std::pair<const char*, Function>, 11> kFunctions{{
        {"edit.begin", &AddonHost::BeginEdit},
        {"edit.end", &AddonHost::EndEdit},
        {"edit.cancel", &AddonHost::CancelEdit},
        {"document.info", &AddonHost::DocumentInfo},
        {"document.selection", &AddonHost::Selection},
        {"document.export", &AddonHost::Export},
        {"document.import", &AddonHost::Import},
        {"ui.status", &AddonHost::ShowStatus},
        {"ui.message", &AddonHost::ShowMessage},
        {"ui.ask", &AddonHost::AskFields},
        {"ui.choose_file", &AddonHost::ChooseFile},
    }};
    if (QThread::currentThread() != thread()) {
        return Answer::Failure("Add-ons may call SPARK3D only from the thread that SPARK3D calls them on");
    }
    if (ending_) {
        return Answer::Failure("SPARK3D is closing");
    }
    try { // Nothing may leave through the add-on, which can come from another compiler.
        if (constexpr std::string_view kModel = "model."; function.starts_with(kModel)) {
            return CallModel(from, function.substr(kModel.size()), arguments);
        }
        const auto found = std::find_if(kFunctions.begin(), kFunctions.end(), [&](const auto& each) { return function == each.first; });
        if (found == kFunctions.end()) {
            return Answer::Failure("SPARK3D has no function " + function);
        }
        const auto given = QJsonDocument::fromJson(QByteArray::fromStdString(arguments));
        return given.isObject() ? (this->*found->second)(given.object()) : Answer::Failure("The arguments of " + function + " are no JSON object");
    } catch (const std::exception& problem) {
        return Answer::Failure(problem.what());
    }
}

Answer AddonHost::CallModel(const Running& from, const std::string& command, const std::string& arguments) {
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    const auto& all = ModelApi::Commands();
    const auto known = std::find_if(all.begin(), all.end(), [&](const auto& each) { return each.name == command; });
    const auto call = [&]() { return ModelApi(edit_.Document()).Call(command, arguments); };
    return known != all.end() && known->changes ? Change(from.addon.name, call) : call();
}

Answer AddonHost::Change(const std::string& title, const std::function<Answer()>& work) {
    if (edit_.IsOpen()) {
        return work();
    }
    if (const QString reason = WhyBusy(); !reason.isEmpty()) {
        return Failed(reason);
    }
    edit_.Begin(title);
    auto answer = work();
    if (!answer) {
        edit_.Cancel();
        return answer;
    }
    const bool changed = edit_.HasChanges();
    const auto ended = edit_.End();
    ShowDone(ended, changed, PlainText(title));
    return ended.ok ? answer : Answer::Failure(ended.error);
}

Answer AddonHost::BeginEdit(const QJsonObject& arguments) {
    if (edit_.IsOpen()) {
        return Answer::Failure(runs_ ? "Everything that a command does is one undo step already" : "The last edit has not ended yet");
    }
    if (const QString reason = WhyNoModel().isEmpty() ? WhyBusy() : WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    const QString title = arguments["title"].toString();
    edit_.Begin(title.isEmpty() ? tr("Add-On").toStdString() : title.toStdString());
    return Done();
}

Answer AddonHost::EndEdit(const QJsonObject&) {
    if (runs_ || !edit_.IsOpen()) {
        return Answer::Failure("There is no edit to end");
    }
    const bool changed = edit_.HasChanges();
    const auto ended = edit_.End();
    if (changed) {
        workspace_.Report(ended, tr("The add-on has changed the document. Undo takes back all of it."));
    }
    return ended.ok ? Done() : Answer::Failure(ended.error);
}

Answer AddonHost::CancelEdit(const QJsonObject&) {
    if (runs_ || !edit_.IsOpen()) {
        return Answer::Failure("There is no edit to cancel");
    }
    edit_.Cancel();
    return Done();
}

Answer AddonHost::DocumentInfo(const QJsonObject&) {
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
                 {"content", QString::number(edit_.Document().ContentId())}}); // A text, because JSON numbers are too short for it
}

Answer AddonHost::Selection(const QJsonObject&) {
    return Done({{"selected", DescribeSelection(workspace_.selectedItems_)}});
}

Answer AddonHost::Export(const QJsonObject& arguments) {
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    if (edit_.HasChanges()) {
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

Answer AddonHost::Import(const QJsonObject& arguments) {
    const QString file = arguments["file"].toString();
    if (!QDir::isAbsolutePath(file)) {
        return Answer::Failure("\"file\" has to be a whole path");
    }
    if (const QString reason = WhyNoModel(); !reason.isEmpty()) {
        return Failed(reason);
    }
    const auto parts = workspace_.ImportFile(file, &edit_.Document());
    if (!parts || parts.value.features.empty()) {
        return Answer::Failure(parts ? "The import was canceled" : parts.error);
    }
    return Change(QFileInfo(file).fileName().toStdString(), [&]() {
        auto& session = edit_.Document();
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

Answer AddonHost::ShowStatus(const QJsonObject& arguments) {
    emit workspace_.StatusMessage(arguments["text"].toString());
    return Done();
}

Answer AddonHost::ShowMessage(const QJsonObject& arguments) {
    const QString kind = arguments["kind"].toString();
    const bool asks = kind == QLatin1String("question");
    QMessageBox box(asks                               ? QMessageBox::Question
                    : kind == QLatin1String("warning") ? QMessageBox::Warning
                                                       : QMessageBox::Information,
                    arguments["title"].toString(QStringLiteral("SPARK3D")), arguments["text"].toString(),
                    asks ? QMessageBox::Yes | QMessageBox::No : QMessageBox::Ok, &workspace_);
    box.setTextFormat(Qt::PlainText);
    return Done({{"yes", box.exec() == QMessageBox::Yes}});
}

Answer AddonHost::AskFields(const QJsonObject& arguments) {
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

Answer AddonHost::ChooseFile(const QJsonObject& arguments) {
    const QString kind = arguments["kind"].toString(QStringLiteral("open"));
    const QString title = arguments["title"].toString();
    const QString name = arguments["name"].toString();
    const QString filter = arguments["filter"].toString();
    const QString file = kind == QLatin1String("save")     ? files::SaveFileName(&workspace_, title, name, filter)
                         : kind == QLatin1String("folder") ? files::ExistingDirectory(&workspace_, title, name)
                                                           : files::OpenFileName(&workspace_, title, name, filter);
    return Done({{"file", file}});
}

} // namespace spark3d::ui::desktop
