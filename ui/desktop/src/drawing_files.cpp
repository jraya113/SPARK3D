// Drawings in files of their own. They show parts, assemblies and presentations that stay in theirs, so
// the session is empty while one is open.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <QDate>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QTabWidget>

#include <algorithm>
#include <array>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;

namespace {

/// Settings of the drawing that its file keeps. Everything else belongs to the models.
constexpr std::array kOwnProperties{kDrawingProperty};

QString DrawableFilter() {
    return DesktopWorkspace::tr("Parts, Assemblies and Presentations (%1)").arg(ModelPatterns() + QLatin1Char(' ') + PresentationPatterns());
}

} // namespace

// --- Starting one ---

void DesktopWorkspace::OnNewDrawing() {
    if (!OnFinishSketch()) {
        return;
    }
    if (byTouch_) { // A tablet has no tabs, so its drawings stay with their model.
        if (atHome_) {
            const QString model = files::OpenFileName(this, tr("Choose What to Draw"), QString(), DrawableFilter());
            if (model.isEmpty() || !OpenInTab(model)) {
                return;
            }
        }
        OnDrawingOfDocument();
        return;
    }
    QString model;
    if (!atHome_ && !drawingFile_ && !session_.ListBodies().empty()) {
        if (!HasFileToDraw()) {
            return;
        }
        model = documentPath_;
    }
    const auto paper = AskForPaper(true);
    if (!paper) {
        return;
    }
    if (!StartNewDocument(tr("Drawing%1"))) {
        return;
    }
    StartDrawingFile(*paper, model);
    emit StatusMessage(tr("Use Base View to choose a part or an assembly and to put it on the sheet."));
}

void DesktopWorkspace::OnDrawingOfDocument() {
    // A drawing that was started already is shown as it is.
    if (IsDrawingUntouched() && !StartDrawing()) {
        return;
    }
    OpenDrawing();
}

bool DesktopWorkspace::HasFileToDraw() {
    if (!documentPath_.isEmpty()) {
        return true; // Changes that are not saved yet show too, as long as the document is open.
    }
    QMessageBox question(QMessageBox::Question, tr("New Drawing"), tr("A drawing shows the file of a model. Save %1 first?").arg(documentName_),
                         QMessageBox::Save | QMessageBox::Cancel, this);
    question.setObjectName(QStringLiteral("saveModelFirst"));
    return question.exec() == QMessageBox::Save && OnSave();
}

void DesktopWorkspace::StartDrawingFile(const Drawing& start, const QString& model) {
    BeDrawingFile();
    drawing_.Reset(start);
    drawingStarted_ = true;
    if (drawingCanvas_) {
        drawingCanvas_->FitAll();
    }
    if (!model.isEmpty()) {
        drawingFile_->latest = QString::fromStdString(document::ComponentFileName(ToPath(model)));
    }
    MarkSaved();
    GoToTab(drawingTabIndex_);
    emit DocumentMutated();
}

void DesktopWorkspace::BeDrawingFile() {
    drawingFile_ = std::make_shared<DrawingFile>();
    session_.AllowOnlyRecord(document::kLengthUnitRecord);
}

void DesktopWorkspace::OnSaveDrawingAsFile() {
    if (drawingFile_) {
        OnSaveAs();
        return;
    }
    if (byTouch_) {
        Refuse(tr("Drawings in files of their own can only be made in Desktop mode so far."));
        return;
    }
    if (!HasFileToDraw()) {
        return;
    }
    Drawing copy = drawing_.Get();
    const std::string model = document::ComponentFileName(ToPath(documentPath_));
    copy.sources = {{0, model}};
    const auto unit = Unit();
    if (!StartNewDocument(documentName_ + QLatin1Char(' ') + tr("Drawing%1"))) {
        return;
    }
    if (unit != Unit()) {
        auto state = session_.ExportState();
        document::SetUnit(state, unit);
        static_cast<void>(session_.LoadState(state));
    }
    documentName_ = QFileInfo(QString::fromStdString(model)).completeBaseName();
    StartDrawingFile(copy, QString::fromStdString(model));
    isRecovered_ = true; // There is something to save.
    UpdateDocumentTitle();
    OnSaveAs();
}

// --- The file ---

document::SheetFile DesktopWorkspace::DrawingFileToSave(const QString& file, QStringList* left) const {
    auto state = WholeState(file, left);
    document::SheetFile out;
    Drawing drawing = drawing_.Get();
    drawing::DropUnusedSources(drawing);
    for (const auto& source : std::exchange(drawing.sources, {})) {
        out.models[source.id] = source.file;
    }
    out.records = std::move(state.records);
    for (const char* name : kOwnProperties) {
        if (auto own = state.properties.extract(name)) {
            out.properties.insert(std::move(own));
        }
    }
    out.properties[kDrawingProperty] = drawing::Serialize(drawing);
    return out;
}

kernel::Result<document::DocumentState> DesktopWorkspace::LoadDrawingFile(const QString& file) {
    using Out = kernel::Result<document::DocumentState>;
    auto read = document::LoadSheetFile(ToPath(file));
    if (!read) {
        return Out::Failure(read.error);
    }
    auto drawing = drawing::Parse(read.value.properties[kDrawingProperty]);
    if (!drawing) {
        return Out::Failure(drawing.error);
    }
    drawing.value.sources.clear();
    for (const auto& [id, model] : read.value.models) {
        drawing.value.sources.push_back({id, model});
    }
    auto state = document::DocumentOf({});
    state.records = std::move(read.value.records);
    state.properties[kDrawingProperty] = drawing::Serialize(drawing.value);
    state.properties[kDrawingFileProperty] = "1";
    return Out::Success(std::move(state));
}

// --- The models ---

QString DesktopWorkspace::StampOfModel() const {
    // The drawing shows more of a document than its session.
    return QStringLiteral("%1 %2 %3").arg(session_.ContentId()).arg(partColors_).arg(presentation_ ? QString() : exploded_.ToText()) + documentName_;
}

void DesktopWorkspace::TakeDrawnModel(int id, DrawnModel& into, double unit) {
    into.model = MakeDrawingModel(id);
    into.info = DrawingInfo();
    into.info.tolerances.clear();
    if (const auto annotations = mbd::Parse(session_.Record(mbd::kAnnotationsRecord))) {
        into.info.tolerances = mbd::GeneralNote(annotations.value, unit);
    }
    drawing::SetSource(id, into.info);
    into.arrangements = DrawingArrangements();
    into.overlays = OverlayChoices();
    into.shown = presentation_ ? presentation_->shown : 0;
    into.kind = presentation_ ? DrawnModel::Kind::Presentation : IsAssembly() ? DrawnModel::Kind::Assembly : DrawnModel::Kind::Part;
    into.bodies.clear();
    for (const auto& body : session_.ListBodies()) {
        into.bodies.emplace_back(drawing::SourcePrefix(id) + body.id, NameOfPart(body.id));
    }
    into.files.clear();
    const auto add = [&](const QString& file) { into.files.emplace_back(file, QFileInfo(PresentFile(file)).lastModified()); };
    add(into.file);
    if (presentation_) {
        add(presentation_->model);
    }
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == document::FeatureType::Component && !generators::IsLibraryKey(f.componentFile)) {
            add(QString::fromStdString(f.componentFile));
        }
    }
    into.error = into.model->Empty() ? tr("%1 has no body that a drawing can show").arg(QFileInfo(into.file).fileName()) : QString();
}

bool DesktopWorkspace::UpdateDrawnModel(int id, DrawnModel& drawn) {
    // While the members hold another document, for example to print it, the open ones are not in their places.
    const auto open = withDocument_ > 0 ? nullptr : DocumentAt(drawn.file);
    const double unit = document::MillimetersIn(Unit());
    if (open && open != shown_) {
        bool isNew = false;
        WithDocument(*open, [&]() {
            const QString stamp = StampOfModel();
            if (drawn.model && drawn.stamp == stamp) {
                return;
            }
            TakeDrawnModel(id, drawn, unit);
            drawn.stamp = stamp;
            isNew = true;
        });
        return isNew;
    }
    if (withDocument_ > 0 && drawn.model && !drawn.stamp.isEmpty()) {
        return false; // Taken from an open document, which may be newer than its file.
    }
    const bool isSame = drawn.stamp.isEmpty() && !drawn.files.empty() &&
                        std::all_of(drawn.files.begin(), drawn.files.end(), [](const auto& each) { return QFileInfo(PresentFile(each.first)).lastModified() == each.second; });
    if (isSame) {
        return false;
    }
    const QString place = PresentFile(drawn.file);
    const QString name = QFileInfo(place).fileName();
    const auto model = std::exchange(drawn.model, nullptr);
    drawn.files = {{drawn.file, QFileInfo(place).lastModified()}};
    drawn.stamp.clear();
    if (!QFileInfo::exists(place)) {
        drawn.error = tr("%1 is not where the drawing expects it").arg(name);
        return true;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const QString error = WithDocumentIn(place, [&]() { TakeDrawnModel(id, drawn, unit); });
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        drawn.error = tr("%1 cannot be used: %2").arg(name, error);
        drawn.model = nullptr;
    }
    return true;
}

void DesktopWorkspace::UpdateDrawnModels() {
    bool isNew = !drawingFile_->all;
    const auto sources = drawing_.Get().sources; // The members can hold another document meanwhile.
    const auto file = drawingFile_;
    for (const auto& source : sources) {
        auto& drawn = file->models[source.id];
        const QString path = QString::fromStdString(source.file);
        if (drawn.file != path) {
            drawn = {};
            drawn.file = path;
        }
        isNew = UpdateDrawnModel(source.id, drawn) || isNew;
    }
    if (isNew) {
        CombineDrawnModels();
    }
}

void DesktopWorkspace::CombineDrawnModels() {
    std::map<int, drawing::ModelSource> all;
    for (const auto& [id, drawn] : drawingFile_->models) {
        all[id] = {drawn.error.isEmpty() ? drawn.model : nullptr, drawn.error.toStdString()};
    }
    drawingFile_->all = drawing::Model::Of(std::move(all));
}

drawing::DocumentInfo DesktopWorkspace::DrawingFileInfo() const {
    drawing::DocumentInfo info;
    info.title = documentName_.toStdString();
    info.date = QDate::currentDate().toString(Qt::ISODate).toStdString();
    info.unit = document::MillimetersIn(Unit());
    bool isFirst = true;
    for (const auto& [id, drawn] : drawingFile_->models) {
        if (!drawn.model) {
            continue;
        }
        if (std::exchange(isFirst, false)) { // As in Autodesk Inventor, the title block speaks of the first model.
            info.material = drawn.info.material;
            info.tolerances = drawn.info.tolerances;
            info.properties = drawn.info.properties;
        }
        info.sources[id] = {drawn.info.parts, drawn.info.density, drawn.info.versions, drawn.info.cuts};
        info.harnesses.insert(info.harnesses.end(), drawn.info.harnesses.begin(), drawn.info.harnesses.end());
    }
    return info;
}

std::vector<int> DesktopWorkspace::DrawnIds() const {
    if (!drawingFile_) {
        return {0};
    }
    std::vector<int> ids;
    for (const auto& source : drawing_.Get().sources) {
        ids.push_back(source.id);
    }
    return ids;
}

int DesktopWorkspace::DrawnIdInUse() const {
    if (!drawingFile_) {
        return 0;
    }
    const auto& sheet = drawingCanvas_->CurrentSheet();
    const auto* view = drawing::FindView(sheet, drawingCanvas_->Selected());
    if (!view && !sheet.views.empty()) {
        view = &sheet.views.front();
    }
    const auto ids = DrawnIds();
    return view ? drawing::SourceOf(sheet, *view) : ids.empty() ? 0 : ids.front();
}

std::vector<QString> DesktopWorkspace::FilesToDraw() const {
    std::vector<QString> files;
    const auto add = [&files](const QString& file) {
        if (!file.isEmpty() && OwnFileOf(file) != package::OwnFile::Drawing && std::find(files.begin(), files.end(), file) == files.end()) {
            files.push_back(file);
        }
    };
    add(drawingFile_->latest);
    for (const auto& source : drawing_.Get().sources) {
        add(PresentFile(QString::fromStdString(source.file)));
    }
    for (const auto& file : OpenFiles(false)) {
        add(QString::fromStdString(document::ComponentFileName(ToPath(file))));
    }
    return files;
}

QString DesktopWorkspace::AskWhatToDraw() {
    const QString near = drawingFile_ && !drawingFile_->latest.isEmpty() ? QFileInfo(drawingFile_->latest).absolutePath() : QString();
    const QString file = files::OpenFileName(this, tr("Choose What to Draw"), near, ModelFilter());
    return file.isEmpty() ? QString() : QString::fromStdString(document::ComponentFileName(ToPath(file)));
}

std::optional<int> DesktopWorkspace::DrawnIdOf(const QString& file) {
    auto& models = drawingFile_->models;
    std::optional<int> id;
    int next = 0;
    for (const auto& source : drawing_.Get().sources) {
        id = PresentFile(QString::fromStdString(source.file)) == PresentFile(file) ? std::optional(source.id) : id;
        next = std::max(next, source.id + 1);
    }
    for (const auto& [known, drawn] : models) {
        id = !id && PresentFile(drawn.file) == PresentFile(file) ? std::optional(known) : id;
        next = std::max(next, known + 1);
    }
    const bool isNew = !id;
    if (isNew) {
        id = next;
        models[next].file = file;
    }
    auto& drawn = models[*id];
    const bool isChanged = UpdateDrawnModel(*id, drawn);
    if (!drawn.error.isEmpty()) {
        const QString error = drawn.error;
        if (isNew) {
            models.erase(*id);
        }
        Refuse(error + QLatin1Char('.'));
        return std::nullopt;
    }
    drawingFile_->latest = file;
    if (isChanged || !drawingFile_->all) {
        CombineDrawnModels();
        drawingCanvas_->SetModel(drawingFile_->all, DrawingInfo());
    }
    return id;
}

void DesktopWorkspace::OnReplaceDrawnModel(int id) {
    const auto* source = drawing::FindSource(drawing_.Get(), id);
    if (!source) {
        return;
    }
    const QString before = QFileInfo(QString::fromStdString(source->file)).fileName();
    const QString file = AskWhatToDraw();
    if (file.isEmpty()) {
        return;
    }
    DrawnModel drawn;
    drawn.file = file;
    static_cast<void>(UpdateDrawnModel(id, drawn));
    if (!drawn.error.isEmpty()) {
        Refuse(drawn.error + QLatin1Char('.'));
        return;
    }
    drawingFile_->models[id] = std::move(drawn);
    CombineDrawnModels();
    drawingCanvas_->Edit(tr("Replace Model"), [&](Drawing& drawing, Sheet&) {
        for (auto& each : drawing.sources) {
            each.file = each.id == id ? file.toStdString() : each.file;
        }
    });
    RefreshDrawing();
    emit StatusMessage(tr("The drawing shows %1 in place of %2. Check the dimensions.").arg(QFileInfo(file).fileName(), before));
}

QStringList DesktopWorkspace::LostDrawnModels() const {
    QStringList lost;
    for (const int id : DrawnIds()) {
        if (const auto it = drawingFile_->models.find(id); it != drawingFile_->models.end() && !it->second.error.isEmpty()) {
            lost << it->second.error;
        }
    }
    return lost;
}

} // namespace spark3d::ui::desktop
