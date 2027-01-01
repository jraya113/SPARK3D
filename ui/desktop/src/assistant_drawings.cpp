#include "assistant_drawings.hpp"

#include "assistant_answers.hpp"
#include "assistant_paths.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "picked_file.hpp"
#include "sheet_painter.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/drawing/first_drawing.hpp"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QTabBar>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

// Each step runs in the thread of the document. Nothing here opens a window with a question.
namespace spark3d::ui::desktop {

using namespace answers;
using drawing::Drawing;
using drawing::Sheet;
using package::OwnFile;

namespace {

constexpr int kPictureSide = 1600;
constexpr double kNoteHeight = 3.5;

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

/// The answer of make_drawing
QJsonObject AboutDrawing(const QString& document, const Drawing& next, std::size_t index, const drawing::FirstDrawing& made, std::size_t bodies) {
    QJsonArray views;
    for (const auto& view : next.sheets[index].views) {
        views.append(QJsonObject{
            {"id", view.id}, {"kind", KindOf(view)}, {"scale", QString::fromStdString(drawing::ScaleText(view.scale))}});
    }
    QStringList warnings;
    if (made.isCrowded) {
        warnings << Tr("It is crowded. Look at the sheet, and use larger paper if texts lie on each other");
    }
    const auto& sheet = next.sheets[index];
    QStringList names;
    for (const auto& each : next.sheets) {
        names << QString::fromStdString(each.name);
    }
    return {{"document", document},
            {"all_sheets", ToJson(names)},
            {"sheet", static_cast<int>(index) + 1},
            {"paper_mm", QJsonArray{sheet.width, sheet.height}},
            {"views", views},
            {"bodies", static_cast<int>(bodies)},
            {"dimensions", made.dimensions},
            {"hole_notes", made.notes},
            {"balloons", made.balloons},
            {"warnings", ToJson(warnings)}};
}

} // namespace

struct DesktopWorkspace::AssistantFiles::Drawings::Work {
    std::shared_ptr<OpenDocument> before; // Shown when the drawing was started for this
    std::shared_ptr<OpenDocument> document;
    std::uint64_t content = 0;
    int source = 0;
};

DesktopWorkspace::AssistantFiles::Drawings::Drawings(DesktopWorkspace& workspace, Host host, std::shared_ptr<FileLimits> limits)
    : workspace_(workspace), host_(std::move(host)), limits_(std::move(limits)) {}

QString DesktopWorkspace::AssistantFiles::Drawings::StartDrawing(const QJsonObject& input) const {
    if (const QString busy = workspace_.BusyReason(); !busy.isEmpty()) {
        return busy;
    }
    if (input["upright"].toBool() && !input.contains("paper")) {
        return Tr("Say which paper stands upright");
    }
    if (workspace_.byTouch_) {
        return Tr("Drawings in files of their own can only be made in Desktop mode so far");
    }
    if (workspace_.drawingFile_) {
        return input.contains("standard") || input.contains("projection")
                   ? Tr("This drawing has its standard and projection already. Leave them out, or show the model first to start a new drawing")
                   : QString();
    }
    if (workspace_.session_.ListBodies().empty()) {
        return Tr("There is no body yet");
    }
    if (workspace_.DrawingModel()->Empty()) {
        return Tr("A drawing cannot show a mesh. Convert it to a solid first");
    }
    if (workspace_.documentPath_.isEmpty()) {
        return Tr("A drawing shows the file of a model. Use save_document for %1 first").arg(workspace_.documentName_);
    }
    const QString model = workspace_.documentPath_;
    const auto unit = workspace_.Unit();
    Drawing paper = workspace_.commands_->sheets.FreshDrawing();
    if (const QString standard = input["standard"].toString(); !standard.isEmpty()) {
        paper.standard = standard == QLatin1String("ISO") ? drawing::DimensionStandard::Iso : drawing::DimensionStandard::Asme;
    }
    if (const QString projection = input["projection"].toString(); !projection.isEmpty()) {
        paper.projection =
            projection == QLatin1String("first angle") ? drawing::Projection::FirstAngle : drawing::Projection::ThirdAngle;
    }
    if (!workspace_.StartNewDocument(Tr("Drawing%1"))) {
        return Tr("A new document cannot be started now. %1").arg(workspace_.errorLabel_->text());
    }
    if (unit != workspace_.Unit()) {
        auto state = workspace_.session_.ExportState();
        document::SetUnit(state, unit);
        static_cast<void>(workspace_.session_.LoadState(state));
    }
    workspace_.StartDrawingFile(paper, model);
    return {};
}

WantedPath DesktopWorkspace::AssistantFiles::Drawings::FileToDraw(const QString& asked) const {
    const auto files = workspace_.FilesToDraw();
    if (asked.isEmpty()) {
        return files.empty() ? WantedPath{{}, Tr("This drawing has no model yet. Say which model to show")} : WantedPath{files.front(), {}};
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
                Tr("There is no saved part or assembly '%1'. Give the name of an open one, or the whole path of a Spark Designer file")
                    .arg(asked)};
    }
    return {path, {}};
}

void DesktopWorkspace::AssistantFiles::Drawings::Close(const Work& work) const {
    if (work.before != work.document && work.document == workspace_.shown_ && !workspace_.IsModified()) {
        workspace_.OnCloseDocument();
        static_cast<void>(workspace_.ShowDocument(work.before));
    }
}

QString DesktopWorkspace::AssistantFiles::Drawings::Begin(Work& work, const QJsonObject& input) const {
    work.before = workspace_.shown_;
    if (const QString reason = StartDrawing(input); !reason.isEmpty()) {
        return reason;
    }
    work.document = workspace_.shown_;
    workspace_.GoToSheet();
    const auto file = FileToDraw(input["model"].toString());
    const auto id = file.error.isEmpty() ? workspace_.DrawnIdOf(file.file) : std::nullopt;
    if (!id) {
        const QString reason = file.error.isEmpty() ? workspace_.errorLabel_->text() : file.error;
        Close(work);
        return reason;
    }
    work.source = *id;
    work.content = workspace_.drawing_.ContentId();
    return {};
}

std::optional<ToolAnswer> DesktopWorkspace::AssistantFiles::Drawings::MakeSheet(Work& work, const QJsonObject& input) const {
    if (!work.document) {
        if (const QString reason = Begin(work, input); !reason.isEmpty()) {
            return Failed(reason);
        }
    }
    if (work.document != workspace_.shown_ || work.content != workspace_.drawing_.ContentId() || !workspace_.BusyReason().isEmpty()) {
        return Failed(
            Tr("The person is working on something else now, so the drawing was not finished. Use list_documents and try again"));
    }
    const auto known = workspace_.DrawnBodies(work.source);
    const auto bodies = BodiesNamed(input["bodies"].toArray(), known, drawing::SourcePrefix(work.source));
    if (!bodies || (input.contains("bodies") && bodies.value.empty())) {
        const QString reason = bodies ? Tr("Name at least one body, or leave bodies out for all of them") : QString::fromStdString(bodies.error);
        Close(work);
        return Failed(reason);
    }
    Drawing next = workspace_.drawing_.Get();
    auto index = static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex());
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
        next.sources.push_back({work.source, workspace_.drawingFile_->models.at(work.source).file.toStdString()});
    }
    drawing::View base;
    base.source = work.source;
    base.arrangement = workspace_.ArrangementToStart(work.source);
    base.bodies = bodies.value;
    const drawing::FirstDrawingOptions options{.isometric = input["isometric"].toBool(true),
                                               .hiddenLines = input["hidden_lines"].toBool(true),
                                               .sizes = input["dimensions"].toBool(true),
                                               .holeNotes = input["hole_notes"].toBool(true),
                                               .partsList = input["parts_list"].toBool(true)};
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    model.Continue();
    const int guesses = model.Guesses();
    const auto made = drawing::MakeFirstDrawing(next, index, model, workspace_.drawingCanvas_->Info(), base, options);
    if (model.Waiting() > 0 || model.Guesses() != guesses) { // The layout follows from what the views show.
        return std::nullopt;
    }
    if (!made) {
        Close(work);
        return Failed(QString::fromStdString(made.error));
    }
    const QJsonObject answer = AboutDrawing(workspace_.documentName_, next, index, made.value, bodies.value.empty() ? known.size() : bodies.value.size());
    workspace_.drawingCanvas_->Edit(Tr("Automatic Drawing"), [&](Drawing& drawing, Sheet&) { drawing = std::move(next); });
    if (workspace_.sheetTabs_) {
        workspace_.sheetTabs_->setCurrentIndex(static_cast<int>(index));
    }
    workspace_.drawingCanvas_->FitAll();
    return Done(answer);
}

ToolAnswer DesktopWorkspace::AssistantFiles::Drawings::Make(const QJsonObject& input) const {
    Work work;
    // Without closing it, a failure would leave an empty drawing behind.
    return Repeat(host_, [&]() { return MakeSheet(work, input); }, [&]() { Close(work); });
}

DesktopWorkspace::AssistantFiles::Drawings::Composed DesktopWorkspace::AssistantFiles::Drawings::Compose(std::optional<int> one) const {
    Composed out;
    const auto& drawing = workspace_.drawing_.Get();
    if (std::none_of(drawing.sheets.begin(), drawing.sheets.end(), HasContent)) {
        out.error = Tr("There is no drawing here. Use make_drawing, or show_document to show one");
        return out;
    }
    const int count = static_cast<int>(drawing.sheets.size());
    if (one && (*one < 0 || *one > count)) {
        out.error = Tr("The drawing has %1 sheets").arg(count);
        return out;
    }
    const auto model = workspace_.DrawingModel();
    if (!model) {
        out.error = Tr("The model of this drawing cannot be shown");
        return out;
    }
    model->Continue();
    const auto info = workspace_.DrawingInfo();
    const int shown = workspace_.drawingCanvas_ ? std::clamp(workspace_.drawingCanvas_->SheetIndex(), 0, count - 1) : 0;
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
}

ToolAnswer DesktopWorkspace::AssistantFiles::Drawings::Look(const QJsonObject& input) const {
    return Repeat(host_, [&]() -> std::optional<ToolAnswer> {
        const auto composed = Compose(input["sheet"].toInt());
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
}

ToolAnswer DesktopWorkspace::AssistantFiles::Drawings::Export(const QJsonObject& input) const {
    return Repeat(host_, [&]() -> std::optional<ToolAnswer> {
        if (const QString busy = workspace_.BusyReason(); !busy.isEmpty()) {
            return Failed(busy);
        }
        const auto wanted = WantedFile(input["file"].toString(), workspace_.documentPath_, FolderOf(workspace_));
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
        const auto program = isDwg ? workspace_.DwgProgram() : std::filesystem::path();
        if (isDwg && program.empty()) {
            return Failed(Tr("DWG files cannot be written on this device. Export the sheet as DXF instead"));
        }
        if (const QString reason = limits_->WhyNot(file, input, FolderOf(workspace_)); !reason.isEmpty()) {
            return Failed(reason);
        }
        const auto composed = Compose(isPdf && !input.contains("sheet") ? std::nullopt : std::optional(input["sheet"].toInt()));
        if (!composed.error.isEmpty()) {
            return Failed(composed.error);
        }
        if (composed.isPending) {
            return std::nullopt;
        }
        const auto written = WritePickedFile(file, [&](const std::filesystem::path& path) {
            return isPdf   ? WriteSheetsPdf(composed.sheets, QString::fromStdU16String(path.u16string()), workspace_.documentName_)
                   : isDwg ? drawing::ExportDwg(composed.sheets.front(), path, program)
                           : drawing::ExportDxf(composed.sheets.front(), path);
        });
        if (!written) {
            return Failed(QString::fromStdString(written.error));
        }
        limits_->Remember(file);
        QStringList warnings = Problems(composed.sheets);
        if (!isPdf && !composed.sheets.front().pictures.empty()) {
            warnings << Tr("Pictures and shaded faces were left out, because this format cannot hold them");
        }
        auto answer = About(file);
        answer["sheets"] = static_cast<int>(composed.sheets.size());
        answer["warnings"] = ToJson(warnings);
        emit workspace_.StatusMessage(Tr("Exported drawing: %1").arg(file));
        return Done(answer);
    });
}

} // namespace spark3d::ui::desktop
