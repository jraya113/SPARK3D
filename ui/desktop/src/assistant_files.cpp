#include "assistant_files.hpp"

#include "assistant_answers.hpp"
#include "assistant_drawings.hpp"
#include "assistant_paths.hpp"
#include "disk_changes.hpp"
#include "document_address.hpp"
#include "drawing_file_models.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/file_formats.hpp"
#endif
#ifdef SPARK3D_HAS_BUILDINGS
#include "building_controller.hpp"
#endif

#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

using namespace answers;
using package::OwnFile;

namespace {

const char* const kNothing = R"({"type": "object", "properties": {}})";

const char* const kShowSchema =
    R"({"type": "object", "required": ["document"], "properties": {
  "document": {"type": "string", "description": "Name or file from list_documents"}}})";

const char* const kSaveSchema =
    R"({"type": "object", "required": [], "properties": {
  "file": {"type": "string", "description": "Whole path of the new file, or only a name to put it beside the document, or into the Documents folder when it has no file yet. Spark Designer adds the ending. Left out: the file that the document has"},
  "replace": {"type": "boolean", "description": "Replace another file that is there already. Only when the person wants that. They can forbid it"}}})";

const char* const kExportSchema =
    R"({"type": "object", "required": ["file"], "properties": {
  "file": {"type": "string", "description": "Whole path, or only a name to put it beside the document. The ending decides about the format: .step, .iges, .brep, .stl, .3mf, .obj, .ply or .glb"},
  "bodies": {"type": "array", "items": {"type": "string"}, "description": "IDs of the bodies to export. All when left out"},
  "replace": {"type": "boolean", "description": "Replace a file that is there already. Only when the person wants that. They can forbid it"}}})";

const char* const kMakeSchema =
    R"({"type": "object", "required": [], "properties": {
  "model": {"type": "string", "description": "For a sheet that shows another file than the one before, such as a single part of an assembly: the name of an open part or assembly, or the whole path of its Spark Designer file"},
  "bodies": {"type": "array", "items": {"type": "string"}, "description": "For a sheet of some of the bodies, such as one leg of a frame: their IDs, their whole names, or the names of the features that made them. A name that ends in * stands for all that begin like that. The parts list, balloons and sizes follow. All when left out"},
  "sheet_name": {"type": "string", "description": "Shown on the tab of the sheet"},
  "paper": {"type": "string", "enum": ["A4", "A3", "A2", "A1", "A0", "ANSI A", "ANSI B", "ANSI C", "ANSI D", "ANSI E"], "description": "The usual paper of the person when left out"},
  "upright": {"type": "boolean", "description": "The long side of the paper goes up. Needs paper"},
  "standard": {"type": "string", "enum": ["ASME", "ISO"], "description": "How sizes are written. Only for a new drawing"},
  "projection": {"type": "string", "enum": ["third angle", "first angle"], "description": "Only for a new drawing"},
  "isometric": {"type": "boolean", "description": "With an isometric view. true when left out"},
  "hidden_lines": {"type": "boolean", "description": "true when left out"},
  "dimensions": {"type": "boolean", "description": "true when left out"},
  "hole_notes": {"type": "boolean", "description": "Size, depth, thread and count of each kind of hole. true when left out"},
  "parts_list": {"type": "boolean", "description": "With balloons, for a model of several bodies. true when left out"},
  "title": {"type": "string"}, "number": {"type": "string"}, "revision": {"type": "string"},
  "author": {"type": "string", "description": "Only a name that the person gave you for this"},
  "date": {"type": "string"},
  "tolerances": {"type": "string", "description": "The general ones for the title block, such as X.X ±0.2"},
  "notes": {"type": "array", "items": {"type": "string"}, "description": "General notes. They get numbers"}}})";

const char* const kLookSchema =
    R"({"type": "object", "required": [], "properties": {
  "sheet": {"type": "integer", "description": "1 for the first one. The one that is shown when left out"},
  "area": {"type": "array", "items": {"type": "number"}, "description": "Only this part of the paper, larger: [left, bottom, right, top] in mm from the lower left corner"}}})";

const char* const kDrawingFileSchema =
    R"({"type": "object", "required": ["file"], "properties": {
  "file": {"type": "string", "description": "Whole path, or only a name to put it beside the document. The ending decides about the format: .pdf, .dxf or .dwg"},
  "sheet": {"type": "integer", "description": "1 for the first one. When left out, a PDF file gets all sheets, and the others the one that is shown"},
  "replace": {"type": "boolean", "description": "Replace a file that is there already. Only when the person wants that. They can forbid it"}}})";

QString NameOf(OwnFile kind) {
    switch (kind) {
    case OwnFile::Assembly:
        return QStringLiteral("assembly");
    case OwnFile::Drawing:
        return QStringLiteral("drawing");
    case OwnFile::Presentation:
        return QStringLiteral("presentation");
    default:
        return QStringLiteral("part");
    }
}

} // namespace

QJsonArray DesktopWorkspace::AssistantFiles::List(const DesktopWorkspace& workspace) {
    QJsonArray all;
    for (const auto& each : Documents(workspace)) {
        all.append(QJsonObject{{"name", each.name},
                               {"file", QDir::toNativeSeparators(each.file)},
                               {"kind", NameOf(each.kind)},
                               {"unsaved_changes", each.isModified},
                               {"shown", each.isShown}});
    }
    return all;
}

std::optional<QString> DesktopWorkspace::AssistantFiles::Show(DesktopWorkspace& workspace, const QString& asked) {
    const auto all = Documents(workspace);
    const QString path = QDir::fromNativeSeparators(asked);
    std::vector<Entry> found;
    std::copy_if(all.begin(), all.end(), std::back_inserter(found),
                 [&](const Entry& e) { return e.name == asked || (!e.file.isEmpty() && QDir::fromNativeSeparators(e.file) == path); });
    if (found.size() != 1) {
        return found.empty() ? Tr("No open document is called '%1'. list_documents shows them").arg(asked)
                             : Tr("Several open documents are called '%1'. Give the file instead").arg(asked);
    }
    if (!workspace.ShowDocument(found.front().document)) {
        return Tr("%1 cannot be shown now. %2").arg(asked, workspace.errorLabel_->text());
    }
    return std::nullopt;
}

QString DesktopWorkspace::AssistantFiles::FolderOf(const DesktopWorkspace& workspace) {
    const QString near = !workspace.documentPath_.isEmpty()                                    ? workspace.documentPath_
                         : workspace.drawingFile_ && !workspace.drawingFile_->latest.isEmpty() ? workspace.drawingFile_->latest
                                                                                               : QString();
    return near.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : FolderWith(near);
}

ToolAnswer DesktopWorkspace::AssistantFiles::Save(DesktopWorkspace& workspace, FileLimits& limits, const QJsonObject& input) {
    if (const QString busy = workspace.BusyReason(); !busy.isEmpty()) {
        return Failed(busy);
    }
    QString file = workspace.documentPath_;
    bool isOther = false;
    if (input.contains("file")) {
        const auto wanted = WantedFile(input["file"].toString(), workspace.documentPath_, FolderOf(workspace));
        if (!wanted.error.isEmpty()) {
            return Failed(wanted.error);
        }
        // The own file can still have an old ending.
        const bool isOwn = !file.isEmpty() && QDir::cleanPath(QDir::fromNativeSeparators(file)) == wanted.file;
        const QString inModel = workspace.drawingFile_ && file.isEmpty() ? FileContents(workspace).PlaceOfDrawing() : QString();
        file = isOwn ? file : WithEndingOfNew(wanted.file);
        const bool isInModel = !inModel.isEmpty() && FileWith(inModel) == file;
        if (isInModel) {
            file = inModel; // The drawing goes into the file of its open model, which replaces nothing there.
        }
        isOther = !isOwn && !isInModel && QDir::cleanPath(QDir::fromNativeSeparators(workspace.documentPath_)) != file;
        if (const QString reason = isOther ? limits.WhyNot(file, input, FolderOf(workspace)) : QString(); !reason.isEmpty()) {
            return Failed(reason);
        }
    }
    if (file.isEmpty()) {
        return Failed(Tr("%1 has no file yet. Ask the person where to save it, or give a file").arg(workspace.documentName_));
    }
    if (const QString reason = workspace.WhyNotOver(file); !reason.isEmpty()) {
        return Failed(reason);
    }
    if (const QString reason = WhyNotInVault(file); !reason.isEmpty()) {
        return Failed(reason);
    }
    if (!isOther && workspace.findChild<DiskChanges*>()->HasChanged(file)) {
        return Failed(Tr("%1 was changed by something else after it was opened, and saving would undo that. Ask the person to save it").arg(ShownFile(file)));
    }
    const bool isMade = isOther || limits.IsMade(FileWith(file));
    if (const QString reason = workspace.WriteDocument(file); !reason.isEmpty()) {
        return Failed(reason);
    }
    if (isMade) {
        limits.Remember(FileWith(file));
    }
    auto answer = About(file);
    answer["kind"] = NameOf(workspace.KindOfFile());
    return Done(answer);
}

ToolAnswer DesktopWorkspace::AssistantFiles::ExportModel(DesktopWorkspace& workspace, FileLimits& limits, const QJsonObject& input) {
    if (const QString busy = workspace.BusyReason(); !busy.isEmpty()) {
        return Failed(busy);
    }
    if (workspace.drawingFile_) {
        return Failed(Tr("A drawing is shown. Use export_drawing, or show_document to show the model first"));
    }
    const auto known = workspace.session_.ListBodies();
    if (known.empty()) {
        return Failed(Tr("There is no body yet"));
    }
    std::vector<std::string> bodies;
    for (const auto& id : input["bodies"].toArray()) {
        bodies.push_back(id.toString().toStdString());
        if (std::none_of(known.begin(), known.end(), [&](const auto& body) { return body.id == bodies.back(); })) {
            return Failed(Tr("There is no body '%1'").arg(id.toString()));
        }
    }
    if (input.contains("bodies") && bodies.empty()) {
        return Failed(Tr("Name at least one body, or leave bodies out for all of them"));
    }
    const auto wanted = WantedFile(input["file"].toString(), workspace.documentPath_, FolderOf(workspace));
    if (!wanted.error.isEmpty()) {
        return Failed(wanted.error);
    }
#ifdef SPARK3D_HAS_PRESENTATION
    const auto* format = io::FormatOf(ToPath(wanted.file));
    // Only the binary form of glTF is written.
    if (!format || (format->kind == io::FileKind::Gltf && !wanted.file.endsWith(QStringLiteral(".glb"), Qt::CaseInsensitive))) {
        return Failed(Tr(
            "The name has to end in .step, .iges, .brep, .stl, .3mf, .obj, .ply or .glb. Use save_document for Spark Designer's own files and export_drawing for .pdf, .dxf and .dwg"));
    }
#endif
    if (const QString reason = limits.WhyNot(wanted.file, input, FolderOf(workspace)); !reason.isEmpty()) {
        return Failed(reason);
    }
    const auto written = workspace.WriteBodies(wanted.file, bodies);
    if (!written) {
        return Failed(QString::fromStdString(written.error));
    }
    limits.Remember(wanted.file);
    auto answer = About(wanted.file);
    answer["bodies"] = static_cast<int>((bodies.empty() ? known.size() : bodies.size()) - written.value.size());
    if (!written.value.empty()) {
        QStringList names;
        for (const auto& name : written.value) {
            names << QString::fromStdString(name);
        }
        answer["warnings"] = ToJson({Tr("This format cannot hold these meshes: %1").arg(names.join(QStringLiteral(", ")))});
    }
    return Done(answer);
}

std::vector<ExtraTool> DesktopWorkspace::AssistantFiles::Tools(DesktopWorkspace& workspace, const Host& host) {
    DesktopWorkspace* const w = &workspace;
    // Starts empty each time that the connection is turned on.
    const auto limits = std::make_shared<FileLimits>();
    const Drawings drawings(workspace, host, limits);

    /// For tools that need one visit to the document
    const auto once = [host](std::function<ToolAnswer(const QJsonObject&)> use) {
        return [host, use = std::move(use)](const std::string& arguments) {
            return Repeat(host, [&]() { return std::optional(use(Parse(arguments))); });
        };
    };
    std::vector<ExtraTool> tools{
        {"list_documents",
         "The open documents: parts, assemblies, drawings and presentations. All other tools work on the one that is shown", kNothing,
         false, once([w](const QJsonObject&) { return Done({{"documents", List(*w)}}); })},
        {"show_document", "Shows another open document, for example the part again after make_drawing", kShowSchema, true,
         once([w](const QJsonObject& input) {
             if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
                 return Failed(busy);
             }
             const auto problem = Show(*w, input["document"].toString());
             return problem ? Failed(*problem) : Done({{"documents", List(*w)}});
         })},
        {"save_document",
         "Saves the document that is shown as a Spark Designer file: a part, an assembly or a drawing. It can be opened and changed later",
         kSaveSchema, true, once([w, limits](const QJsonObject& input) { return Save(*w, *limits, input); })},
        {"export_model",
         "Writes the bodies of the part or assembly that is shown to a file for other programs: STEP, IGES, BREP, STL, 3MF, OBJ, PLY or GLB",
         kExportSchema, true, once([w, limits](const QJsonObject& input) { return ExportModel(*w, *limits, input); })},
        {"make_drawing",
         "Makes an engineering drawing of the part or assembly that is shown: the best front view, the views beside it that are needed, dimensions, notes at holes and a filled title block. The model must have been saved. The drawing opens in a tab of its own and is shown then. While a drawing is shown, this adds a sheet to it, also for another model, so an assembly and its parts can share one drawing. A sheet can also show only some bodies of a model, such as one welded part of a frame. Sheets are tabs below the drawing. Afterwards check it with look_at_drawing, keep it with save_document, and write PDF, DXF or DWG with export_drawing",
         kMakeSchema, true, [drawings](const std::string& arguments) { return drawings.Make(Parse(arguments)); }},
        {"look_at_drawing", "A picture of a sheet of the drawing that is shown", kLookSchema, false,
         [drawings](const std::string& arguments) { return drawings.Look(Parse(arguments)); }},
        {"export_drawing", "Writes the drawing that is shown to a PDF, DXF or DWG file", kDrawingFileSchema, true,
         [drawings](const std::string& arguments) { return drawings.Export(Parse(arguments)); }},
    };
#ifdef SPARK3D_HAS_BUILDINGS
    if (auto* building = BuildingController::Of(workspace)) {
        for (auto& tool : building->Tools(limits)) {
            tools.push_back({std::move(tool.name), std::move(tool.description), std::move(tool.schema), tool.changes, once(std::move(tool.run))});
        }
    }
#endif
    return tools;
}

} // namespace spark3d::ui::desktop
