#include "assistant_files.hpp"

#include "document_address.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "picked_file.hpp"
#include "sheet_painter.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/first_drawing.hpp"
#include "spark3d/package/linked_file.hpp"
#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/file_formats.hpp"
#endif
#ifdef SPARK3D_HAS_PDM
#include "spark3d/services/pdm/workspace.hpp"
#endif

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
#include <QStandardPaths>
#include <QStringList>
#include <QTabBar>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using drawing::Drawing;
using drawing::Sheet;
using package::OwnFile;
using services::mcp::ExtraTool;
using services::mcp::ToolAnswer;
using Runner = AssistantConnection::Runner;
/// A part of the work in the thread of the document. Nothing when it has to be
/// called again a little later.
using Step = std::function<std::optional<ToolAnswer>()>;

constexpr auto kPause = std::chrono::milliseconds(50);
constexpr auto kLongestWait = std::chrono::seconds(150); // AI programs give up after about three minutes.
constexpr int kPictureSide = 1600;
constexpr double kNoteHeight = 3.5;

const char* const kNothing = R"({"type": "object", "properties": {}})";

const char* const kShowSchema =
    R"({"type": "object", "required": ["document"], "properties": {
  "document": {"type": "string", "description": "Name or file from list_documents"}}})";

const char* const kSaveSchema =
    R"({"type": "object", "required": [], "properties": {
  "file": {"type": "string", "description": "Whole path of the new file, or only a name to put it beside the document, or into the Documents folder when it has no file yet. SPARK3D adds the ending. Left out: the file that the document has"},
  "replace": {"type": "boolean", "description": "Replace another file that is there already. Only when the person wants that"}}})";

const char* const kExportSchema =
    R"({"type": "object", "required": ["file"], "properties": {
  "file": {"type": "string", "description": "Whole path, or only a name to put it beside the document. The ending decides about the format: .step, .iges, .brep, .stl, .3mf, .obj, .ply or .glb"},
  "bodies": {"type": "array", "items": {"type": "string"}, "description": "IDs of the bodies to export. All when left out"},
  "replace": {"type": "boolean", "description": "Replace a file that is there already. Only when the person wants that"}}})";

const char* const kMakeSchema =
    R"({"type": "object", "required": [], "properties": {
  "model": {"type": "string", "description": "For a sheet that shows another file than the one before, such as a single part of an assembly: the name of an open part or assembly, or the whole path of its SPARK3D file"},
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
  "replace": {"type": "boolean", "description": "Replace a file that is there already. Only when the person wants that"}}})";

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

/// The IDs in the drawing of the bodies that an AI program names, see kMakeSchema.
kernel::Result<std::vector<std::string>> BodiesNamed(const QJsonArray& asked, const std::vector<DesktopWorkspace::DrawnBody>& known, const std::string& prefix) {
    using Out = kernel::Result<std::vector<std::string>>;
    std::vector<std::string> out;
    for (const auto& each : asked) {
        const QString text = each.toString().trimmed();
        const bool isStart = text.size() > 1 && text.endsWith(QLatin1Char('*'));
        const QString start = text.chopped(isStart ? 1 : 0);
        bool isFound = false;
        const auto fits = [&](const QString& name) { return isStart ? name.startsWith(start, Qt::CaseInsensitive) : name.compare(text, Qt::CaseInsensitive) == 0; };
        for (const auto& body : known) {
            const auto& id = body.id;
            const bool isMeant = id == prefix + text.toStdString() || fits(body.name) || fits(body.step);
            if (!isMeant || text.isEmpty()) {
                continue;
            }
            isFound = true;
            if (std::find(out.begin(), out.end(), id) == out.end()) {
                out.push_back(id);
            }
        }
        if (!isFound) {
            QStringList names;
            constexpr std::size_t kMost = 40;
            for (std::size_t i = 0; i < std::min(kMost, known.size()); ++i) {
                names << known[i].Label();
            }
            return Out::Failure(Tr("There is no body '%1'. The bodies are: %2").arg(text, names.join(QStringLiteral(", ")) + (known.size() > kMost ? QStringLiteral(", ...") : QString())).toStdString());
        }
    }
    return Out::Success(std::move(out));
}

QJsonObject Parse(const std::string& arguments) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).object();
}

ToolAnswer Failed(const QString& reason) {
    return {false, reason.toStdString(), {}};
}

ToolAnswer Done(const QJsonObject& answer) {
    return {true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}};
}

/// Calls `step` until it has an answer. The window stays usable in between.
ToolAnswer Repeat(const Runner& run, const Step& step, const std::function<void()>& giveUp = {}) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    for (;;) {
        std::optional<ToolAnswer> answer;
        if (!run([&]() { answer = step(); })) {
            return Failed(Tr("SPARK3D has stopped the connection"));
        }
        if (answer) {
            return *answer;
        }
        if (std::chrono::steady_clock::now() > end) {
            if (giveUp) {
                static_cast<void>(run(giveUp));
            }
            return Failed(Tr("The views of this model take too long to draw. Leave out hidden lines, or draw fewer parts"));
        }
        std::this_thread::sleep_for(kPause);
    }
}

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

/// A file that an assistant wants to write.
struct Wanted {
    QString file;
    QString error;
};

/// The server that a path leads to, also when it does so only after "/./" and the like are taken out.
std::string ServerBehind(const QString& path) {
    const std::string server = package::ServerOf(path.toStdString());
    return server.empty() ? package::ServerOf(QDir::cleanPath(QDir::fromNativeSeparators(path)).toStdString()) : server;
}

/// `document` is the file of the open document, and `folder` where a name without one goes.
Wanted WantedFile(const QString& asked, const QString& document, const QString& folder) {
    const auto wrong = [](const QString& reason) { return Wanted{{}, reason}; };
    QString file = QDir::fromNativeSeparators(asked.trimmed());
    // Windows signs in to a server that it is asked about, so look at the name only.
    if (const auto server = ServerBehind(file); !server.empty() && server != package::ServerOf(document.toStdString())) {
        return wrong(Tr("Files on other computers are only written by the person"));
    }
    if (!QDir::isAbsolutePath(file) || file.startsWith(QLatin1Char(':'))) {
        if (file.contains(QLatin1Char('/'))) {
            return wrong(Tr("Give the whole path of the file, or only its name"));
        }
        file = folder + QLatin1Char('/') + file;
    }
    const QString name = file.section(QLatin1Char('/'), -1);
    const auto isBad = [](QChar c) { return c < QLatin1Char(' ') || QStringLiteral("<>:\"|?*").contains(c); };
    if (name.isEmpty() || name.startsWith(QLatin1Char('.')) || std::any_of(name.begin(), name.end(), isBad)) {
        return wrong(Tr("'%1' cannot be the name of a file").arg(name));
    }
    file = QDir::cleanPath(file);
    if (const QString place = QFileInfo(file).absolutePath(); !QFileInfo(place).isDir()) {
        return wrong(Tr("There is no folder %1").arg(QDir::toNativeSeparators(place)));
    }
    return {file, {}};
}

QString WhyNotInVault([[maybe_unused]] const QString& file) {
#ifdef SPARK3D_HAS_PDM
    if (const auto tracked = services::pdm::Workspace::Find(ToPath(FileWith(file))); tracked && !tracked->checkedOut) {
        return Tr("%1 belongs to a vault and is not checked out. Ask the person to check it out in the PDM tab, or choose another name")
            .arg(QFileInfo(file).fileName());
    }
#endif
    return {};
}

QString WhyNotReplace(const QString& file, const QJsonObject& input) {
    const QFileInfo info(file);
    if (info.isDir()) {
        return Tr("%1 is a folder").arg(QDir::toNativeSeparators(file));
    }
    if ((info.exists() || info.isSymLink()) && !input["replace"].toBool()) {
        return Tr("%1 is there already. Choose another name, or ask the person whether to replace it").arg(QDir::toNativeSeparators(file));
    }
    return WhyNotInVault(file);
}

QJsonObject About(const QString& file) {
    return {{"file", QDir::toNativeSeparators(file)}, {"bytes", QFileInfo(file).size()}};
}

QJsonArray ToJson(const QStringList& texts) {
    return QJsonArray::fromStringList(texts);
}

bool HasContent(const Sheet& sheet) {
    return !(sheet.views.empty() && sheet.tables.empty() && sheet.notes.empty() && sheet.sketches.empty() && sheet.pictures.empty());
}

/// Sizes of paper in the list count the wide side first.
std::optional<std::pair<double, double>> PaperOf(const QJsonObject& input) {
    const std::string name = input["paper"].toString().toStdString();
    const auto size = std::find_if(drawing::kSheetSizes.begin(), drawing::kSheetSizes.end(), [&](const auto& s) { return name == s.name; });
    if (size == drawing::kSheetSizes.end()) {
        return std::nullopt;
    }
    return input["upright"].toBool() ? std::pair(size->height, size->width) : std::pair(size->width, size->height);
}

void FillTitleBlock(drawing::TitleBlock& block, const QJsonObject& input) {
    for (const auto& [key, field] :
         {std::pair{"title", &block.title}, std::pair{"number", &block.number}, std::pair{"author", &block.author},
          std::pair{"revision", &block.revision}, std::pair{"date", &block.date}, std::pair{"tolerances", &block.tolerances}}) {
        if (input.contains(QLatin1String(key))) {
            *field = input[QLatin1String(key)].toString().simplified().toStdString();
        }
    }
}

/// The notes in the lower left corner. When they are there first, texts that lie on them count as crowded.
void AddNotes(Drawing& drawing, Sheet& sheet, const QJsonArray& texts) {
    if (texts.isEmpty()) {
        return;
    }
    QStringList lines{Tr("NOTES:")};
    for (const auto& text : texts) {
        lines << QStringLiteral("%1. %2").arg(lines.size()).arg(text.toString().simplified());
    }
    constexpr double kFromEdge = 15.0;
    constexpr double kLine = 1.6 * kNoteHeight;
    drawing::Note note;
    note.text = lines.join(QLatin1Char('\n')).toStdString();
    note.height = kNoteHeight;
    note.at = {kFromEdge, kFromEdge + kLine * static_cast<double>(lines.size() - 1)};
    drawing::AddNote(drawing, sheet, std::move(note));
}

const char* KindOf(const drawing::View& view) {
    switch (view.kind) {
    case drawing::ViewKind::Base:
        return view.pictorial ? "isometric" : "base";
    case drawing::ViewKind::Projected:
        return view.pictorial ? "isometric" : "projected";
    case drawing::ViewKind::Auxiliary:
        return "auxiliary";
    case drawing::ViewKind::Section:
        return "section";
    case drawing::ViewKind::Detail:
        return "detail";
    case drawing::ViewKind::Draft:
        return "draft";
    }
    return "";
}

/// What an assistant should know about finished sheets.
QStringList Problems(const std::vector<drawing::SheetGraphics>& sheets) {
    QStringList problems;
    std::size_t lost = 0;
    for (const auto& sheet : sheets) {
        lost += sheet.lost.size();
        for (const auto& error : sheet.errors) {
            problems << Tr("A view is missing: %1").arg(QString::fromStdString(error));
        }
    }
    if (lost > 0) {
        problems << Tr("%1 dimensions or balloons have lost their edges and show a question mark").arg(lost);
    }
    return problems;
}

} // namespace

std::vector<ExtraTool> DesktopWorkspace::AssistantFiles::Tools(DesktopWorkspace& workspace, const Runner& run) {
    DesktopWorkspace* const w = &workspace;

    // --- Several documents ---
    const auto list = [w]() {
        QJsonArray all;
        for (const auto& each : Documents(*w)) {
            all.append(QJsonObject{{"name", each.name},
                                   {"file", QDir::toNativeSeparators(each.file)},
                                   {"kind", NameOf(each.kind)},
                                   {"unsaved_changes", each.isModified},
                                   {"shown", each.isShown}});
        }
        return all;
    };
    const auto show = [w](const QString& asked) -> std::optional<QString> {
        const auto all = Documents(*w);
        const QString path = QDir::fromNativeSeparators(asked);
        std::vector<Entry> found;
        std::copy_if(all.begin(), all.end(), std::back_inserter(found),
                     [&](const Entry& e) { return e.name == asked || (!e.file.isEmpty() && QDir::fromNativeSeparators(e.file) == path); });
        if (found.size() != 1) {
            return found.empty() ? Tr("No open document is called '%1'. list_documents shows them").arg(asked)
                                 : Tr("Several open documents are called '%1'. Give the file instead").arg(asked);
        }
        if (!w->ShowDocument(found.front().document)) {
            return Tr("%1 cannot be shown now. %2").arg(asked, w->errorLabel_->text());
        }
        return std::nullopt;
    };

    // --- Files ---
    const auto folderOf = [w]() {
        const QString near = !w->documentPath_.isEmpty()                             ? w->documentPath_
                             : w->drawingFile_ && !w->drawingFile_->latest.isEmpty() ? w->drawingFile_->latest
                                                                                     : QString();
        return near.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : FolderWith(near);
    };
    const auto save = [w, folderOf](const QJsonObject& input) {
        if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
            return Failed(busy);
        }
        QString file = w->documentPath_;
        if (input.contains("file")) {
            const auto wanted = WantedFile(input["file"].toString(), w->documentPath_, folderOf());
            if (!wanted.error.isEmpty()) {
                return Failed(wanted.error);
            }
            // The own file can still have an old ending.
            const bool isOwn = !file.isEmpty() && QDir::cleanPath(QDir::fromNativeSeparators(file)) == wanted.file;
            const QString inModel = w->drawingFile_ && file.isEmpty() ? FileContents(*w).PlaceOfDrawing() : QString();
            file = isOwn ? file : WithEndingOfNew(wanted.file);
            if (!inModel.isEmpty() && FileWith(inModel) == file) {
                file = inModel; // The drawing goes into the file of its model.
            }
            if (QDir::cleanPath(QDir::fromNativeSeparators(w->documentPath_)) != file && !isOwn) {
                if (const QString reason = WhyNotReplace(file, input); !reason.isEmpty()) {
                    return Failed(reason);
                }
            }
        }
        if (file.isEmpty()) {
            return Failed(Tr("%1 has no file yet. Ask the person where to save it, or give a file").arg(w->documentName_));
        }
        if (const QString reason = w->WhyNotOver(file); !reason.isEmpty()) {
            return Failed(reason);
        }
        if (const QString reason = WhyNotInVault(file); !reason.isEmpty()) {
            return Failed(reason);
        }
        if (const QString reason = w->WriteDocument(file); !reason.isEmpty()) {
            return Failed(reason);
        }
        auto answer = About(file);
        answer["kind"] = NameOf(w->KindOfFile());
        return Done(answer);
    };
    const auto exportModel = [w, folderOf](const QJsonObject& input) {
        if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
            return Failed(busy);
        }
        if (w->drawingFile_) {
            return Failed(Tr("A drawing is shown. Use export_drawing, or show_document to show the model first"));
        }
        const auto known = w->session_.ListBodies();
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
        const auto wanted = WantedFile(input["file"].toString(), w->documentPath_, folderOf());
        if (!wanted.error.isEmpty()) {
            return Failed(wanted.error);
        }
#ifdef SPARK3D_HAS_PRESENTATION
        const auto* format = io::FormatOf(ToPath(wanted.file));
        // Only the binary form of glTF is written.
        if (!format || (format->kind == io::FileKind::Gltf && !wanted.file.endsWith(QStringLiteral(".glb"), Qt::CaseInsensitive))) {
            return Failed(Tr(
                "The name has to end in .step, .iges, .brep, .stl, .3mf, .obj, .ply or .glb. Use save_document for SPARK3D's own files and export_drawing for .pdf, .dxf and .dwg"));
        }
#endif
        if (const QString reason = WhyNotReplace(wanted.file, input); !reason.isEmpty()) {
            return Failed(reason);
        }
        const auto written = w->WriteBodies(wanted.file, bodies);
        if (!written) {
            return Failed(QString::fromStdString(written.error));
        }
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
    };

    // --- Drawings ---
    /// Starts a drawing in a tab of its own, unless one is shown. Returns why
    /// not, or an empty text.
    const auto startDrawing = [w](const QJsonObject& input) -> QString {
        if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
            return busy;
        }
        if (input["upright"].toBool() && !input.contains("paper")) {
            return Tr("Say which paper stands upright");
        }
        if (w->byTouch_) {
            return Tr("Drawings in files of their own can only be made in Desktop mode so far");
        }
        if (w->drawingFile_) {
            return input.contains("standard") || input.contains("projection")
                       ? Tr("This drawing has its standard and projection already. Leave them out, or show the model first to start a new drawing")
                       : QString();
        }
        if (w->session_.ListBodies().empty()) {
            return Tr("There is no body yet");
        }
        if (w->DrawingModel()->Empty()) {
            return Tr("A drawing cannot show a mesh. Convert it to a solid first");
        }
        if (w->documentPath_.isEmpty()) {
            return Tr("A drawing shows the file of a model. Use save_document for %1 first").arg(w->documentName_);
        }
        const QString model = w->documentPath_;
        const auto unit = w->Unit();
        Drawing paper = w->FreshDrawing();
        if (const QString standard = input["standard"].toString(); !standard.isEmpty()) {
            paper.standard = standard == QLatin1String("ISO") ? drawing::DimensionStandard::Iso : drawing::DimensionStandard::Asme;
        }
        if (const QString projection = input["projection"].toString(); !projection.isEmpty()) {
            paper.projection =
                projection == QLatin1String("first angle") ? drawing::Projection::FirstAngle : drawing::Projection::ThirdAngle;
        }
        if (!w->StartNewDocument(Tr("Drawing%1"))) {
            return Tr("A new document cannot be started now. %1").arg(w->errorLabel_->text());
        }
        if (unit != w->Unit()) {
            auto state = w->session_.ExportState();
            document::SetUnit(state, unit);
            static_cast<void>(w->session_.LoadState(state));
        }
        w->StartDrawingFile(paper, model);
        return {};
    };
    /// What the next sheet shows. `asked` is empty for the same as before.
    const auto fileToDraw = [w](const QString& asked) -> Wanted {
        const auto files = w->FilesToDraw();
        if (asked.isEmpty()) {
            return files.empty() ? Wanted{{}, Tr("This drawing has no model yet. Say which model to show")} : Wanted{files.front(), {}};
        }
        const QString path = QDir::cleanPath(QDir::fromNativeSeparators(asked));
        std::vector<QString> found;
        for (const auto& file : files) {
            if (QDir::cleanPath(QDir::fromNativeSeparators(file)) == path) {
                return {file, {}};
            }
            if (QFileInfo(file).completeBaseName() == asked) {
                found.push_back(file);
            }
        }
        if (found.size() == 1) {
            return {found.front(), {}};
        }
        if (!found.empty()) {
            return {{}, Tr("Several files are called '%1'. Give the whole path").arg(asked)};
        }
        // Windows signs in to a server that it is asked about.
        const bool isLocal =
            ServerBehind(asked).empty() && QDir::isAbsolutePath(path) && !path.startsWith(QLatin1Char(':'));
        const auto kind = OwnFileOf(path);
        if (!isLocal || (kind != OwnFile::Part && kind != OwnFile::Assembly) || !QFileInfo(path).isFile()) {
            return {{},
                    Tr("There is no saved part or assembly '%1'. Give the name of an open one, or the whole path of a SPARK3D file")
                        .arg(asked)};
        }
        return {path, {}};
    };
    const auto make = [w, run, startDrawing, fileToDraw](const QJsonObject& input) {
        struct Work {
            std::shared_ptr<OpenDocument> before; // Shown when the drawing was started for this
            std::shared_ptr<OpenDocument> document;
            std::uint64_t content = 0;
            int source = 0;
        };
        Work work;
        // Without this, a failure would leave an empty drawing behind.
        const auto close = [w, &work]() {
            if (work.before != work.document && work.document == w->shown_ && !w->IsModified()) {
                w->OnCloseDocument();
                static_cast<void>(w->ShowDocument(work.before));
            }
        };
        const auto step = [&]() -> std::optional<ToolAnswer> {
            if (!work.document) {
                work.before = w->shown_;
                if (const QString reason = startDrawing(input); !reason.isEmpty()) {
                    return Failed(reason);
                }
                work.document = w->shown_;
                w->GoToSheet();
                const auto file = fileToDraw(input["model"].toString());
                const auto id = file.error.isEmpty() ? w->DrawnIdOf(file.file) : std::nullopt;
                if (!id) {
                    const QString reason = file.error.isEmpty() ? w->errorLabel_->text() : file.error;
                    close();
                    return Failed(reason);
                }
                work.source = *id;
                work.content = w->drawing_.ContentId();
            }
            if (work.document != w->shown_ || work.content != w->drawing_.ContentId() || !w->BusyReason().isEmpty()) {
                return Failed(
                    Tr("The person is working on something else now, so the drawing was not finished. Use list_documents and try again"));
            }
            const auto known = w->DrawnBodies(work.source);
            const auto bodies = BodiesNamed(input["bodies"].toArray(), known, drawing::SourcePrefix(work.source));
            if (!bodies || (input.contains("bodies") && bodies.value.empty())) {
                const QString reason = bodies ? Tr("Name at least one body, or leave bodies out for all of them") : QString::fromStdString(bodies.error);
                close();
                return Failed(reason);
            }
            Drawing next = w->drawing_.Get();
            auto index = static_cast<std::size_t>(w->drawingCanvas_->SheetIndex());
            if (!next.sheets.at(index).views.empty()) {
                drawing::AddSheet(next);
                index = next.sheets.size() - 1;
            }
            if (const auto paper = PaperOf(input)) {
                drawing::ResizeSheet(next.sheets[index], paper->first, paper->second);
            }
            FillTitleBlock(next.titleBlock, input);
            if (const QString name = input["sheet_name"].toString().simplified(); !name.isEmpty()) {
                next.sheets[index].name = name.toStdString();
            }
            AddNotes(next, next.sheets[index], input["notes"].toArray());
            if (!drawing::FindSource(next, work.source)) {
                next.sources.push_back({work.source, w->drawingFile_->models.at(work.source).file.toStdString()});
            }
            drawing::View base;
            base.source = work.source;
            base.arrangement = w->ArrangementToStart(work.source);
            base.bodies = bodies.value;
            const drawing::FirstDrawingOptions options{.isometric = input["isometric"].toBool(true),
                                                       .hiddenLines = input["hidden_lines"].toBool(true),
                                                       .sizes = input["dimensions"].toBool(true),
                                                       .holeNotes = input["hole_notes"].toBool(true),
                                                       .partsList = input["parts_list"].toBool(true)};
            const auto& model = w->drawingCanvas_->CurrentModel();
            model.Continue();
            const int guesses = model.Guesses();
            const auto made = drawing::MakeFirstDrawing(next, index, model, w->drawingCanvas_->Info(), base, options);
            if (model.Waiting() > 0 || model.Guesses() != guesses) { // The layout follows from what the views show.
                return std::nullopt;
            }
            if (!made) {
                close();
                return Failed(QString::fromStdString(made.error));
            }
            QJsonArray views;
            for (const auto& view : next.sheets[index].views) {
                views.append(QJsonObject{
                    {"id", view.id}, {"kind", KindOf(view)}, {"scale", QString::fromStdString(drawing::ScaleText(view.scale))}});
            }
            QStringList warnings;
            if (made.value.isCrowded) {
                warnings << Tr("It is crowded. Look at the sheet, and use larger paper if texts lie on each other");
            }
            const auto& sheet = next.sheets[index];
            QStringList names;
            for (const auto& each : next.sheets) {
                names << QString::fromStdString(each.name);
            }
            const QJsonObject answer{{"document", w->documentName_},
                                     {"all_sheets", ToJson(names)},
                                     {"sheet", static_cast<int>(index) + 1},
                                     {"paper_mm", QJsonArray{sheet.width, sheet.height}},
                                     {"views", views},
                                     {"bodies", static_cast<int>(bodies.value.empty() ? known.size() : bodies.value.size())},
                                     {"dimensions", made.value.dimensions},
                                     {"hole_notes", made.value.notes},
                                     {"balloons", made.value.balloons},
                                     {"warnings", ToJson(warnings)}};
            w->drawingCanvas_->Edit(Tr("Automatic Drawing"), [&](Drawing& drawing, Sheet&) { drawing = std::move(next); });
            if (w->sheetTabs_) {
                w->sheetTabs_->setCurrentIndex(static_cast<int>(index));
            }
            w->drawingCanvas_->FitAll();
            return Done(answer);
        };
        return Repeat(run, step, close);
    };

    /// The sheets of the drawing that is shown, as soon as their views are
    /// finished. `one` counts from 1, and 0 stands for the sheet that is shown.
    /// Without it: all that belong into a PDF file.
    struct Composed {
        std::vector<drawing::SheetGraphics> sheets;
        QString error;
        bool isPending = false;
    };
    const auto compose = [w](std::optional<int> one) {
        Composed out;
        const auto& drawing = w->drawing_.Get();
        if (std::none_of(drawing.sheets.begin(), drawing.sheets.end(), HasContent)) {
            out.error = Tr("There is no drawing here. Use make_drawing, or show_document to show one");
            return out;
        }
        const int count = static_cast<int>(drawing.sheets.size());
        if (one && (*one < 0 || *one > count)) {
            out.error = Tr("The drawing has %1 sheets").arg(count);
            return out;
        }
        const auto model = w->DrawingModel();
        if (!model) {
            out.error = Tr("The model of this drawing cannot be shown");
            return out;
        }
        model->Continue();
        const auto info = w->DrawingInfo();
        const int shown = w->drawingCanvas_ ? std::clamp(w->drawingCanvas_->SheetIndex(), 0, count - 1) : 0;
        for (int i = 0; i < count; ++i) {
            const auto& sheet = drawing.sheets[static_cast<std::size_t>(i)];
            if (one ? i != (*one > 0 ? *one - 1 : shown) : !sheet.isPrinted || !HasContent(sheet)) {
                continue;
            }
            out.sheets.push_back(drawing::Compose(drawing, static_cast<std::size_t>(i), *model, info));
            out.isPending = out.isPending || out.sheets.back().pending;
        }
        if (out.sheets.empty()) {
            out.error = Tr("All sheets are left out of PDF files. Say which sheet you want");
        }
        return out;
    };
    const auto look = [run, compose](const QJsonObject& input) {
        return Repeat(run, [&]() -> std::optional<ToolAnswer> {
            const auto composed = compose(input["sheet"].toInt());
            if (!composed.error.isEmpty()) {
                return Failed(composed.error);
            }
            if (composed.isPending) {
                return std::nullopt;
            }
            const auto& sheet = composed.sheets.front();
            const QRectF paper(0.0, 0.0, sheet.width, sheet.height); // From the upper left corner
            QRectF area = paper;
            if (input.contains("area")) {
                const auto corners = input["area"].toArray();
                if (corners.size() == 4) {
                    area = QRectF(QPointF(corners[0].toDouble(), sheet.height - corners[3].toDouble()),
                                  QPointF(corners[2].toDouble(), sheet.height - corners[1].toDouble()));
                }
                const bool isSensible = corners.size() == 4 && area.width() >= 1.0 && area.height() >= 1.0;
                area = area.intersected(paper);
                if (!isSensible || area.width() < 1.0 || area.height() < 1.0) {
                    return Failed(
                        Tr("The area is [left, bottom, right, top] in mm on a sheet of %1 x %2 mm").arg(sheet.width).arg(sheet.height));
                }
            }
            const double scale = kPictureSide / std::max(area.width(), area.height());
            QImage image(std::max(1, static_cast<int>(std::lround(area.width() * scale))),
                         std::max(1, static_cast<int>(std::lround(area.height() * scale))), QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.scale(scale, scale);
            painter.translate(-area.topLeft());
            sheets::SheetLook style;
            style.thinnest = 1.0 / scale;
            PaintSheet(painter, sheet, style);
            painter.end();
            QByteArray png;
            QBuffer buffer(&png);
            if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
                return Failed(Tr("The picture could not be written"));
            }
            return ToolAnswer{true, Problems(composed.sheets).join(QLatin1Char('\n')).toStdString(), png.toBase64().toStdString()};
        });
    };
    const auto exportDrawing = [w, run, compose, folderOf](const QJsonObject& input) {
        return Repeat(run, [&]() -> std::optional<ToolAnswer> {
            if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
                return Failed(busy);
            }
            const auto wanted = WantedFile(input["file"].toString(), w->documentPath_, folderOf());
            if (!wanted.error.isEmpty()) {
                return Failed(wanted.error);
            }
            const QString& file = wanted.file;
            const QString ending = QFileInfo(file).suffix().toLower();
            const bool isPdf = ending == QLatin1String("pdf");
            const bool isDwg = ending == QLatin1String("dwg");
            if (!isPdf && !isDwg && ending != QLatin1String("dxf")) {
                return Failed(Tr("The name has to end in .pdf, .dxf or .dwg. Use save_document to keep a drawing that can be changed"));
            }
            const auto program = isDwg ? w->DwgProgram() : std::filesystem::path();
            if (isDwg && program.empty()) {
                return Failed(Tr("DWG files cannot be written on this device. Export the sheet as DXF instead"));
            }
            if (const QString reason = WhyNotReplace(file, input); !reason.isEmpty()) {
                return Failed(reason);
            }
            const auto composed = compose(isPdf && !input.contains("sheet") ? std::nullopt : std::optional(input["sheet"].toInt()));
            if (!composed.error.isEmpty()) {
                return Failed(composed.error);
            }
            if (composed.isPending) {
                return std::nullopt;
            }
            const auto written = WritePickedFile(file, [&](const std::filesystem::path& path) {
                return isPdf   ? WriteSheetsPdf(composed.sheets, QString::fromStdU16String(path.u16string()), w->documentName_)
                       : isDwg ? drawing::ExportDwg(composed.sheets.front(), path, program)
                               : drawing::ExportDxf(composed.sheets.front(), path);
            });
            if (!written) {
                return Failed(QString::fromStdString(written.error));
            }
            QStringList warnings = Problems(composed.sheets);
            if (!isPdf && !composed.sheets.front().pictures.empty()) {
                warnings << Tr("Pictures and shaded faces were left out, because this format cannot hold them");
            }
            auto answer = About(file);
            answer["sheets"] = static_cast<int>(composed.sheets.size());
            answer["warnings"] = ToJson(warnings);
            emit w->StatusMessage(Tr("Exported drawing: %1").arg(file));
            return Done(answer);
        });
    };

    /// For tools that need one visit to the document
    const auto once = [run](std::function<ToolAnswer(const QJsonObject&)> use) {
        return [run, use = std::move(use)](const std::string& arguments) {
            return Repeat(run, [&]() { return std::optional(use(Parse(arguments))); });
        };
    };
    return {
        {"list_documents",
         "The open documents: parts, assemblies, drawings and presentations. All other tools work on the one that is shown", kNothing,
         false, once([list](const QJsonObject&) { return Done({{"documents", list()}}); })},
        {"show_document", "Shows another open document, for example the part again after make_drawing", kShowSchema, true,
         once([w, show, list](const QJsonObject& input) {
             if (const QString busy = w->BusyReason(); !busy.isEmpty()) {
                 return Failed(busy);
             }
             const auto problem = show(input["document"].toString());
             return problem ? Failed(*problem) : Done({{"documents", list()}});
         })},
        {"save_document",
         "Saves the document that is shown as a SPARK3D file: a part, an assembly or a drawing. It can be opened and changed later",
         kSaveSchema, true, once(save)},
        {"export_model",
         "Writes the bodies of the part or assembly that is shown to a file for other programs: STEP, IGES, BREP, STL, 3MF, OBJ, PLY or GLB",
         kExportSchema, true, once(exportModel)},
        {"make_drawing",
         "Makes an engineering drawing of the part or assembly that is shown: the best front view, the views beside it that are needed, dimensions, notes at holes and a filled title block. The model must have been saved. The drawing opens in a tab of its own and is shown then. While a drawing is shown, this adds a sheet to it, also for another model, so an assembly and its parts can share one drawing. A sheet can also show only some bodies of a model, such as one welded part of a frame. Sheets are tabs below the drawing. Afterwards check it with look_at_drawing, keep it with save_document, and write PDF, DXF or DWG with export_drawing",
         kMakeSchema, true, [make](const std::string& arguments) { return make(Parse(arguments)); }},
        {"look_at_drawing", "A picture of a sheet of the drawing that is shown", kLookSchema, false,
         [look](const std::string& arguments) { return look(Parse(arguments)); }},
        {"export_drawing", "Writes the drawing that is shown to a PDF, DXF or DWG file", kDrawingFileSchema, true,
         [exportDrawing](const std::string& arguments) { return exportDrawing(Parse(arguments)); }},
    };
}

} // namespace spark3d::ui::desktop
