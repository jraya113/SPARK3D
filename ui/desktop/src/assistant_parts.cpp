// The tools with which AI programs start documents, place parts and import files.
#include "assistant_files.hpp"
#include "assistant_paths.hpp"
#include "assistant_tools.hpp"
#include "document_address.hpp"
#include "file_path.hpp"
#include "numbered_name.hpp"
#include "own_files.hpp"
#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/file_formats.hpp"
#endif
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>

#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::FeatureNode;
using document::FeatureType;
using package::OwnFile;
using services::mcp::ExtraTool;
using services::mcp::ToolAnswer;

const char* const kNewSchema =
    R"({"type": "object", "required": ["kind"], "properties": {
  "kind": {"type": "string", "enum": ["part", "assembly"]}}})";

const char* const kPlaceSchema =
    R"({"type": "object", "required": ["part"], "properties": {
  "part": {"type": "string", "description": "The name of an open part or assembly that has a file, or the whole path of a Spark Designer file"},
  "version": {"type": "string", "description": "A row of the part's table of sizes. The one that the file shows when left out"},
  "name": {"type": "string", "description": "What this copy is called in the assembly"},
  "position": {"type": "array", "items": {"type": "number"}, "description": "Where the origin of the part goes: [x, y, z] in mm. Beside the other parts when left out"},
  "grounded": {"type": "boolean", "description": "Keeps the part where it is. true for the first part and false for others when left out"}}})";

const char* const kImportSchema =
    R"({"type": "object", "required": ["file"], "properties": {
  "file": {"type": "string", "description": "Whole path of a file on this computer: .step, .stp, .iges, .igs or .brep, or a part of SolidWorks or Inventor"}}})";

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

ToolAnswer Failed(const QString& reason) {
    return {false, reason.toStdString(), {}};
}

ToolAnswer Done(const QJsonObject& answer) {
    return {true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}};
}

/// Windows signs in to a server that it is asked about, so look at the name only.
bool IsLocalPath(const QString& asked, const QString& path) {
    return ServerBehind(asked).empty() && QDir::isAbsolutePath(path) && !path.startsWith(QLatin1Char(':'));
}

/// The file of the part that an AI program names, see kPlaceSchema.
template <typename Entry>
WantedPath PartNamed(const QString& asked, const std::vector<Entry>& open) {
    const QString path = QDir::cleanPath(QDir::fromNativeSeparators(asked));
    std::vector<Entry> found;
    std::copy_if(open.begin(), open.end(), std::back_inserter(found), [&](const auto& each) {
        return each.name == asked || (!each.file.isEmpty() && QDir::cleanPath(QDir::fromNativeSeparators(each.file)) == path);
    });
    if (found.size() > 1) {
        return {{}, Tr("Several open documents are called '%1'. Give the file instead").arg(asked)};
    }
    if (found.size() == 1) {
        const auto& part = found.front();
        if (part.kind != OwnFile::Part && part.kind != OwnFile::Assembly) {
            return {{}, Tr("%1 is neither a part nor an assembly").arg(asked)};
        }
        // The assembly reads the file, so it would show an older part.
        return part.file.isEmpty() || part.isModified ? WantedPath{{}, Tr("%1 has changes that are not in a file yet. Show it and use save_document first").arg(asked)}
                                                      : WantedPath{part.file, {}};
    }
    const auto kind = OwnFileOf(path);
    if (!IsLocalPath(asked, path) || (kind != OwnFile::Part && kind != OwnFile::Assembly) || !QFileInfo(path).isFile()) {
        return {{}, Tr("There is no saved part or assembly '%1'. Give the name of an open one, or the whole path of a Spark Designer file").arg(asked)};
    }
    return {path, {}};
}

/// Empty when SPARK3D can import the file without asking the person anything.
QString WhyNoImport(const QString& asked, const QString& path) {
    if (!IsLocalPath(asked, path) || !QFileInfo(path).isFile()) {
        return Tr("There is no file %1 on this computer. Give its whole path").arg(asked);
    }
#ifdef SPARK3D_HAS_PRESENTATION
    if (const auto* format = io::FormatOf(ToPath(path)); format && format->isMesh) {
        return Tr("%1 is a mesh, and importing it asks for its unit and its detail. Ask the person to import it").arg(QFileInfo(path).fileName());
    }
#endif
    return {};
}

} // namespace

services::mcp::ToolAnswer AssistantTools::NewDocument(DesktopWorkspace& workspace, const QJsonObject& input) {
    const bool isAssembly = input["kind"].toString() == QLatin1String("assembly");
    if (workspace.byTouch_ && workspace.IsModified()) {
        return Failed(Tr("The open document has changes that are not saved. Save it first")); // A tablet has one document.
    }
    if (!workspace.StartNewDocument(isAssembly ? Tr("Assembly%1") : Tr("Part%1"))) {
        return Failed(Tr("A new document cannot be started now. %1").arg(workspace.errorLabel_->text()));
    }
    workspace.isAssembly_ = isAssembly;
    workspace.RefreshFromDocument();
    workspace.GoToTab(workspace.FirstTab());
    return Done({{"name", workspace.documentName_}, {"kind", isAssembly ? "assembly" : "part"}});
}

services::mcp::ToolAnswer AssistantTools::PlacePart(DesktopWorkspace& workspace, const QJsonObject& input) {
    if (!workspace.IsAssembly()) {
        return Failed(Tr("The document that is shown is not an assembly. Start one with new_document, or show one with show_document"));
    }
    const auto wanted = PartNamed(input["part"].toString().trimmed(), DesktopWorkspace::AssistantFiles::Documents(workspace));
    if (!wanted.error.isEmpty()) {
        return Failed(wanted.error);
    }
    const auto place = input["position"].toArray();
    if (input.contains("position") && place.size() != 3) {
        return Failed(Tr("position needs three numbers: [x, y, z]"));
    }
    FeatureNode f = workspace.NewFeature(FeatureType::Component, "");
    f.componentFile = document::ComponentFileName(ToPath(wanted.file));
    f.componentConfiguration = input["version"].toString().toStdString();
    f.component = workspace.components_.Load(f.componentFile, f.componentConfiguration);
    if (!document::IsUsable(*f.component)) {
        return Failed(QString::fromStdString(f.component->error));
    }
    if (!workspace.documentPath_.isEmpty() && document::UsesFile(*f.component, ToPath(workspace.documentPath_))) {
        return Failed(Tr("%1 cannot be placed in itself.").arg(workspace.documentName_));
    }
    const std::string name = input["name"].toString().simplified().toStdString();
    f.name = name.empty() ? NumberedName(f.component->name + ":", workspace.session_.ListFeatures()) : name;
    const auto features = workspace.session_.ListFeatures();
    const bool isFirst = std::none_of(features.begin(), features.end(), [](const auto& other) { return other.type == FeatureType::Component; });
    f.parameters[document::param::kGrounded] = input["grounded"].toBool(isFirst) ? 1.0 : 0.0;
    if (!place.isEmpty()) {
        f.plane.origin = {place[0].toDouble(), place[1].toDouble(), place[2].toDouble()};
    } else if (const auto bounds = kernel::KernelAdapter::ComputeBoundingBox(f.component->shape); bounds && !isFirst) {
        f.plane.origin = workspace.FreeSpot(-bounds.value.min.x);
    }
    if (const auto added = workspace.session_.AddFeature(f); !added.ok) {
        return Failed(QString::fromStdString(added.error));
    }
    const auto placed = workspace.session_.ListFeatures().back();
    workspace.ConnectIMates(placed.outputBodyId);
    const auto& at = placed.plane.origin;
    return Done({{"feature", QString::fromStdString(placed.id)},
                 {"name", QString::fromStdString(placed.name)},
                 {"body", QString::fromStdString(placed.outputBodyId)},
                 {"position", QJsonArray{at.x, at.y, at.z}},
                 {"grounded", placed.parameters.at(document::param::kGrounded) != 0.0}});
}

services::mcp::ToolAnswer AssistantTools::ImportFile(DesktopWorkspace& workspace, const QJsonObject& input, ChangedDocument& changed) {
    if (workspace.drawingFile_ || workspace.presentation_) {
        return Failed(Tr("Show a part or an assembly first, or start one with new_document"));
    }
    const QString asked = input["file"].toString().trimmed();
    const QString file = QDir::cleanPath(QDir::fromNativeSeparators(asked));
    if (const QString reason = WhyNoImport(asked, file); !reason.isEmpty()) {
        return Failed(reason);
    }
    changed.before = workspace.session_.ContentId();
    changed.copy = workspace.session_.Copy(); // The parts, their looks and what is written on them are one undo step.
    const auto parts = workspace.ImportFile(file, changed.copy.get());
    if (!parts) {
        return Failed(QString::fromStdString(parts.error));
    }
    const auto made = changed.copy->AddFeatures(parts.value.features);
    if (!made.ok) {
        return Failed(QString::fromStdString(made.error));
    }
    const int leftOut = DesktopWorkspace::AddFileAnnotations(parts.value, made.affectedBodyIds, *changed.copy);
    if (const auto looked = workspace.AddFileLooks(parts.value, made.affectedBodyIds, *changed.copy); !looked.ok) {
        return Failed(QString::fromStdString(looked.error));
    }
    QJsonArray bodies;
    for (const auto& id : document::BodiesMadeBy(parts.value.features.empty() ? std::vector<FeatureNode>{} : changed.copy->ListFeatures())) {
        if (std::find(made.affectedBodyIds.begin(), made.affectedBodyIds.end(), id) != made.affectedBodyIds.end()) {
            bodies.append(QString::fromStdString(id));
        }
    }
    QJsonObject answer{{"bodies", bodies}};
    if (!parts.value.note.isEmpty()) {
        answer["note"] = parts.value.note;
    }
    if (leftOut > 0) {
        answer["annotations_left_out"] = leftOut;
    }
    return Done(answer);
}

std::vector<ExtraTool> AssistantTools::PartTools(DesktopWorkspace& workspace, const AssistantConnection::Host& host) {
    auto* const w = &workspace;
    const auto once = [w, host](std::function<ToolAnswer(const QJsonObject&)> use) {
        return [w, host, use = std::move(use)](const std::string& arguments) {
            ToolAnswer answer = Failed(Tr("Spark Designer has stopped the connection"));
            static_cast<void>(host.run([&]() {
                const QString busy = w->BusyReason();
                answer = busy.isEmpty() ? use(QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).object()) : Failed(busy);
            }));
            return answer;
        };
    };
    return {
        {"new_document", "Starts a new part or assembly in a tab of its own and shows it. The others stay open. To change the open part, leave this out", kNewSchema,
         true, once([w](const QJsonObject& input) { return NewDocument(*w, input); })},
        {"place_part",
         "Places a saved part or assembly in the assembly that is shown. Every call places one more copy. Afterwards, connect the copies with features of the type Constraint. They follow when the file of the part changes",
         kPlaceSchema, true, once([w, host](const QJsonObject& input) {
             auto answer = PlacePart(*w, input);
             if (answer.ok) {
                 host.changed();
             }
             return answer;
         })},
        {"import_file",
         "Puts the bodies of a file from another program into the part or assembly that is shown. Start a new part first to keep them apart. Their shape is exact, but has no steps to edit",
         kImportSchema, true, [w, host, once](const std::string& arguments) {
             ChangedDocument changed;
             auto answer = once([w, &changed](const QJsonObject& input) { return ImportFile(*w, input, changed); })(arguments);
             // Goes to the thread of the document by itself, so it has to wait until the import has left it.
             if (const QString reason = answer.ok ? host.takeOver(*changed.copy, changed.before, "Import") : QString(); !reason.isEmpty()) {
                 return Failed(reason);
             }
             return answer;
         }},
    };
}

} // namespace spark3d::ui::desktop
