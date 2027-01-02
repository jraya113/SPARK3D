#include "automatic_saving.hpp"
#include "disk_changes.hpp"
#include "document_address.hpp"
#include "document_tiles.hpp"
#include "section_tool.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "drawing_canvas.hpp"
#include "file_contents.hpp"
#include "file_dialogs.hpp"
#include "model_files.hpp"
#include "own_files.hpp"
#include "part_parameter_controller.hpp"
#include "parameter_dialog.hpp"
#include "part_files.hpp"
#include "picked_file.hpp"
#include "recovery_store.hpp"
#include "render_settings.hpp"
#include "rocket_lists.hpp"
#include "rocket_tab.hpp"
#include "title_label.hpp"
#include "view_cube_controller.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/openrocket_import.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#ifdef SPARK3D_HAS_PDM
#include "pdm_page.hpp"
#include "pdm_views.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#endif
#ifdef SPARK3D_HAS_BUILDINGS
#include "building_controller.hpp"
#endif

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kDrawing = kDrawingProperty;
constexpr const char* kSimulation = "simulation";
constexpr const char* kRender = "render";
constexpr const char* kDevice = "device";
constexpr const char* kBoardRecord = "circuitBoard";
constexpr const char* kCircuit = "circuit";
constexpr const char* kWiring = "wiring";
constexpr const char* kAircraft = "aircraft";
constexpr const char* kView = "view";
constexpr const char* kSheet = "parameterSheet";
constexpr const char* kExploded = kExplodedProperty;
constexpr const char* kRocketFlight = "rocketFlight";
// Only in the automatic copy of a presentation, which holds the model too
constexpr const char* kPresentedModel = "presentationModel";
constexpr const char* kPresentedView = "presentationView";

} // namespace

bool DesktopWorkspace::IsModified() const {
    return isRecovered_ || session_.ContentId() != savedContentId_ || drawing_.ContentId() != savedDrawingId_ || activeMaterial_ != savedMaterial_ ||
           activeAppearanceId_ != savedAppearanceId_ || circuitSetup_ != savedCircuitSetup_ || wiring_ != savedWiring_ ||
           aircraftData_ != savedAircraftData_ || sheetPath_ != savedSheetPath_ ||
           rocket_->SetupText() != savedRocketSetup_ || *render_ != *savedRender_ ||
           (presentation_ ? presentation_->model != presentation_->savedModel : exploded_.ToText() != savedExploded_) ||
           viewCube_->IsModified() || SimulationIsModified() ||
           SketchHasChanges();
}

void DesktopWorkspace::MarkSaved() {
    isRecovered_ = false;
    automaticSaving_->ForgetRecovery();
    savedContentId_ = session_.ContentId();
    savedDrawingId_ = drawing_.ContentId();
    savedMaterial_ = activeMaterial_;
    MarkSimulationSaved();
    savedAppearanceId_ = activeAppearanceId_;
    savedCircuitSetup_ = circuitSetup_;
    savedWiring_ = wiring_;
    savedAircraftData_ = aircraftData_;
    viewCube_->MarkSaved();
    savedSheetPath_ = sheetPath_;
    savedRender_ = render_;
    savedRocketSetup_ = rocket_->SetupText();
    savedExploded_ = exploded_.ToText();
    if (presentation_) {
        presentation_->savedModel = presentation_->model;
    }
    UpdateDocumentTitle();
}

void DesktopWorkspace::UpdateDocumentTitle() {
    QString name = documentName_;
#ifdef SPARK3D_HAS_PDM
    if (pdmPage_) {
        name = NameWithBranch(pdmPage_->Root(), FileWith(documentPath_), name);
    }
#endif
    if (const QString file = QFileInfo(FileWith(documentPath_)).completeBaseName(); IsInsideFile(documentPath_) && file != documentName_) {
        name = tr("%1 (in %2)").arg(name, file);
    }
    const QString title = name + (IsModified() ? QStringLiteral(" *") : QString());
    constexpr int kWidestName = 260;
    const QString shortened = activeDocTab_->fontMetrics().elidedText(title, Qt::ElideMiddle, kWidestName);
    activeDocTab_->setText(shortened);
    activeDocTab_->setToolTip(shortened == title ? QString() : title);
    // A presentation or a drawing usually has the name of its model.
    activeDocTab_->setToolButtonStyle(presentation_ || drawingFile_ ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonTextOnly);
    activeDocTab_->setIcon(presentation_  ? MakeCadIcon(QStringLiteral("new-presentation"), 16)
                           : drawingFile_ ? MakeCadIcon(QStringLiteral("new-drawing"), 16)
                                          : QIcon());
    tiles_->SetTitle(title);
    titleLabel_->SetTitle(tr("%1  -  SPARK3D").arg(title), title);
    if (title != documentTitle_) {
        documentTitle_ = title;
        emit DocumentTitleChanged(title);
    }
}

QString DesktopWorkspace::ContentText() const { return QStringLiteral("%1 %2").arg(session_.ContentId()).arg(drawing_.ContentId()); }

bool DesktopWorkspace::ConfirmDiscard(bool forgetsRecovery) {
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
    }
    session_.EndFeatureEdit(); // The command that opened the panel only goes on after this.
    if (!IsModified()) {
        return true;
    }
    const auto answer = QMessageBox::warning(
        this, tr("Unsaved Changes"), tr("Save the changes to %1 first?").arg(documentName_),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        return OnSave();
    }
    if (answer == QMessageBox::Discard) {
        if (forgetsRecovery) {
            automaticSaving_->ForgetRecovery();
        }
        return true;
    }
    return false;
}

bool DesktopWorkspace::StartNewDocument(const QString& name) {
    if (!homeTab_->isChecked()) {
        isReplaceable_ = false; // It is on show, so it must not vanish.
    }
    return InNewTab([this, &name]() {
        ClearDocument(name);
        return true;
    });
}

void DesktopWorkspace::ClearDocument(const QString& name) {
    if (inSketch_) {
        ExitSketchMode();
    }
    session_.Reset();
    UseUnitOfNewDocuments();
    SetSheet({});
    drawing_.Reset(commands_->sheets.FreshDrawing());
    drawingStarted_ = false;
    if (drawingCanvas_) {
        drawingCanvas_->FitAll();
    }
    static_cast<void>(LoadSimulation({}));
    ResetRender({});
    device_.reset();
    boardRecord_.clear();
    circuitSetup_.clear();
    wiring_.clear();
    aircraftData_.clear();
    viewCube_->Unlock();
    sectionTool_->EndSection();
    SetObjectVisibility({});
    hiddenBodies_.clear();
    takenView_ = {};
    openEnvironments_.clear();
    isAssembly_ = false;
    partColors_ = false;
    viewCube_->ChangeDocumentView(NewDocumentView(viewCube_->Options()));
    RestoreMaterial({});
    rocket_->SetSetupText({});
    documentPath_.clear();
    isReplaceable_ = false;
    returnTo_.clear();
    surroundings_.reset();
    presentation_.reset();
    drawingFile_.reset();
    exploded_ = {};
    LeaveExplodedView();
    documentName_ = name.arg(++docCounter_);
    ShowHome(false);
    ClearError();
    MarkSaved();
    emit DocumentMutated();
    GoHome(false);
    emit StatusMessage(tr("Started %1.").arg(documentName_));
}

bool DesktopWorkspace::OnSave() {
    if (!OnFinishSketch()) {
        return false; // A file without the drawn changes would look saved.
    }
    if (!documentPath_.isEmpty()) {
        return SaveTo(documentPath_);
    }
    if (const QString place = drawingFile_ ? FileContents(*this).PlaceOfDrawing() : QString(); !place.isEmpty()) {
        return SaveTo(place); // As in one file for everything, the drawing goes where its model is.
    }
#ifdef SPARK3D_HAS_PDM
    if (const auto saved = SaveNewIntoVault()) {
        return *saved;
    }
#endif
    return OnSaveAs();
}

package::OwnFile DesktopWorkspace::KindOfFile() const {
    using package::OwnFile;
    return presentation_ ? OwnFile::Presentation : drawingFile_ ? OwnFile::Drawing : IsAssembly() ? OwnFile::Assembly : OwnFile::Part;
}

bool DesktopWorkspace::OnSaveAs() {
    if (!OnFinishSketch()) {
        return false;
    }
    const QString title = presentation_ ? tr("Save Presentation") : drawingFile_ ? tr("Save Drawing") : tr("Save Document");
    // As in Autodesk Inventor, a new drawing gets the folder of its model.
    const QString beside = IsInsideFile(documentPath_) ? documentPath_ : drawingFile_ ? drawingFile_->latest : QString();
    const QString folder = FolderToSuggest(beside);
    const bool isOnDisk = !documentPath_.isEmpty() && !IsInsideFile(documentPath_);
    const QString file = AskWhereToSave(this, title, isOnDisk ? documentPath_ : folder + documentName_ + EndingOfNew(), KindOfFile());
    return !file.isEmpty() && FileContents(*this).SaveAsOther(file);
}

document::DocumentState DesktopWorkspace::WholeState(const QString& file, QStringList* left) const {
    auto state = session_.ExportState();
    StoreMaterial(state);
    // A document whose drawing was never used stays free of it.
    if (const auto text = drawing::Serialize(drawing_.Get()); drawingFile_ || text != drawing::Serialize(commands_->sheets.FreshDrawing())) {
        state.properties[kDrawing] = text;
    }
    if (auto studies = SaveSimulation(); !studies.empty()) {
        state.properties[kSimulation] = std::move(studies);
    }
    if (*render_ != RenderSettings{}) {
        state.properties[kRender] = ToText(*render_, file, left);
    }
    if (presentation_) {
        state.properties[kPresentedModel] = presentation_->model.toStdString();
        state.properties[kPresentedView] = std::to_string(presentation_->shown);
    } else if (const QString exploded = exploded_.ToText(); !exploded.isEmpty()) {
        state.properties[kExploded] = exploded.toStdString();
    }
    if (drawingFile_) {
        state.properties[kDrawingFileProperty] = "1";
    }
    if (isAssembly_) {
        state.properties[kAssembly] = "1";
    }
    if (device_) {
        state.properties[kDevice] = electronics::Serialize(*device_);
    }
    if (const auto board = state.records.find(kBoardRecord); board != state.records.end()) {
        auto record = electronics::ParseBoardRecord(board->second);
        record.device.reset(); // It is in the properties, where assemblies look for it.
        if (const QString from = QString::fromStdString(record.source.file); !from.isEmpty()) {
            // The place on this computer is nobody else's business.
            const QString place = file.isEmpty() ? from : QDir(FolderWith(file)).relativeFilePath(from);
            record.source.file = (QDir::isAbsolutePath(place) && !file.isEmpty() ? QFileInfo(from).fileName() : place).toStdString();
        }
        board->second = electronics::Serialize(record);
    }
    if (!circuitSetup_.empty()) {
        state.properties[kCircuit] = circuitSetup_;
    }
    if (!wiring_.empty()) {
        state.properties[kWiring] = wiring_;
    }
    if (!aircraftData_.empty()) {
        state.properties[kAircraft] = aircraftData_;
    }
    if (viewCube_->Document() != DocumentView{}) {
        state.properties[kView] = Serialize(viewCube_->Document());
    }
    if (const auto flight = rocket_->SetupText(); !flight.empty()) {
        state.properties[kRocketFlight] = flight;
    }
    if (const QString sheet = SheetBeside(file); !sheet.isEmpty()) {
        state.properties[kSheet] = sheet.toStdString();
    }
    return state;
}

QString DesktopWorkspace::WhyNotOver(const QString& file) const {
    const auto other = DocumentAt(file);
    return other && other != shown_ ? tr("%1 is open in another tab. Close it there first, or choose another name.").arg(NameWithEnding(file)) : QString();
}

bool DesktopWorkspace::SaveTo(const QString& file) {
    QString reason = WhyNotOver(file);
    if (reason.isEmpty() && file == documentPath_ && !findChild<DiskChanges*>()->MayReplace(file, this)) {
        return false;
    }
#ifdef SPARK3D_HAS_PDM
    if (reason.isEmpty() && !MayWriteTo(file)) {
        return false;
    }
#endif
    if (reason.isEmpty() && !presentation_ && !drawingFile_ && !findChild<PartParameterController*>()->SaveParts()) {
        return false;
    }
    if (reason.isEmpty()) {
        reason = WriteDocument(file);
    }
    if (!reason.isEmpty()) {
        Refuse(reason);
        QMessageBox::critical(this, tr("Save"), reason);
    }
    return reason.isEmpty();
}

QString DesktopWorkspace::WriteDocument(const QString& file) {
    QStringList left;
    const auto saved = WritePickedFile(file, [&](const std::filesystem::path& path) {
        return presentation_  ? document::SavePresentation(PresentationToSave(file, &left), path, &presentation_->unusedMedia)
               : drawingFile_ ? document::SaveSheetFile(DrawingFileToSave(file, &left), path)
                             : document::SaveDocument(WholeState(file, &left), path, FileContents(*this).CopiesFor(file));
    });
    if (!saved) {
        return saved.error.empty() ? tr("The file could not be written.") : QString::fromStdString(saved.error);
    }
    documentPath_ = file;
    components_.DraftWasSaved(document::ComponentFileName(ToPath(file)));
    findChild<DiskChanges*>()->Note(file);
    documentName_ = QFileInfo(NameWithEnding(file)).completeBaseName();
    AddRecentFile(FileWith(LastingPlaceOf(file).file));
    if (!IsInsideFile(file)) {
        KeepPicture(file);
    }
    ClearError();
    MarkSaved();
    FileContents(*this).TakeRevision();
    if (auto* root = modelBrowser_->topLevelItem(0); root && !presentation_ && !drawingFile_ && !surroundings_) {
        const QSignalBlocker quiet(modelBrowser_);
        root->setText(0, documentName_); // It can be a new name.
    }
    RefreshDrawing(); // The title block shows the name of the document.
    if (!left.isEmpty()) {
        emit StatusMessage(tr("Saved %1. It does not remember these files of the Render tab, because they are in another folder: %2. "
                              "Put them into the folder of the document and choose them again.")
                               .arg(ShownFile(file), left.join(QStringLiteral(", "))));
        return {};
    }
    emit StatusMessage(sheetPath_.isEmpty() || !SheetBeside(file).isEmpty()
                           ? tr("Saved %1").arg(ShownFile(file))
                           : tr("Saved %1. It does not remember its spreadsheet, because that is in another folder. "
                                "Put both into one folder and link it again.")
                                 .arg(ShownFile(file)));
    return {};
}

void DesktopWorkspace::OnOpen() {
    const QString file = files::OpenFileName(this, tr("Open"), QString(), OpenFilter(true));
    if (!file.isEmpty()) {
        OpenInTab(file);
    }
}

bool DesktopWorkspace::OpenFile(const QString& file) {
#ifdef SPARK3D_HAS_BUILDINGS
    if (QFileInfo(ShownFile(file)).suffix().compare(QLatin1String("ifc"), Qt::CaseInsensitive) == 0) {
        return BuildingController::Of(*this)->OpenFile(file);
    }
#endif
    if (!ReadDocument(file, nullptr)) {
        return false;
    }
    OpenFormsOfDocument();
    return true;
}

QString DesktopWorkspace::WithNewEnding(const QString& file, package::OwnFile kind, QString& note) {
    const QFileInfo info(file);
    // A tablet lets an app write to a picked file, but not rename it.
    if (!package::HasOldEnding(file.toStdString()) || IsFileAddress(file) || !CoreCanOpen(file) || info.isSymLink()) {
        return file;
    }
    if (IsInVault(file)) {
        return file; // The vault knows it by its name.
    }
    const QString named = NewNameFor(file, kind);
    if (named.isEmpty()) {
        note = tr("Opened %1. It keeps its old ending, because there is a file %2 already.").arg(file, QFileInfo(WithEndingOfNew(file)).fileName());
        return file;
    }
    // Never replaces a file, also not one that came just now.
    if (!info.isWritable() || !QFile::rename(file, named)) {
        note = tr("Opened %1. It keeps its old ending, because it cannot be renamed.").arg(file);
        return file;
    }
    MoveRecentFile(file, named);
    note = tr("Opened %1. SPARK3D gave it the new ending.").arg(named);
    return named;
}

bool DesktopWorkspace::ReadDocument(const QString& file, const RecoveredDocument* recovered) {
    // A copy names its pictures and its spreadsheet from the place of the document.
    QString place = recovered ? PresentFile(PlaceNow(recovered->original)) : file;
    const QFileInfo info(place);
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        Refuse(picked.Error());
        QMessageBox::critical(this, tr("Open"), picked.Error());
        return false;
    }
    const QString& path = picked.ReadablePath();
    // Android's file addresses have no extension, but the copy is named like the file.
    const bool isRocket = path.endsWith(QStringLiteral(".ork"), Qt::CaseInsensitive);
    const bool isOwn = IsModelFile(path);
    const bool isPresentation = OwnFileOf(path) == package::OwnFile::Presentation;
    bool isDrawing = OwnFileOf(path) == package::OwnFile::Drawing;
    std::optional<Presentation> presentation;
    kernel::Result<document::DocumentState> state;
    QString note;
    QStringList differences; // Of a rocket from its design
    QString repairs;
    bool isDraft = false;
    std::optional<electronics::Device> device;
    if (isPresentation) {
        presentation = Presentation{};
        auto loaded = LoadPresented(path, *presentation);
        if (!loaded) {
            return false; // The user does not look for the model.
        }
        state = std::move(*loaded);
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    } else if (isDrawing) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        state = LoadDrawingFile(path);
    } else if (isOwn) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        if (const auto draft = recovered ? nullptr : components_.Drafts().Find(document::ComponentFileName(ToPath(path)))) {
            state = kernel::Result<document::DocumentState>::Success(*draft); // It has changes from an assembly.
            isDraft = true;
        } else if (leaveOutOnOpen_.empty() || recovered) {
            state = document::LoadDocument(ToPath(path), &components_);
        } else if (state = document::LoadDocumentWithoutParts(ToPath(path), components_); state) {
            document::LeaveOutParts(state.value, leaveOutOnOpen_, components_);
        }
        if (const auto& kept = state.value.properties; recovered && kept.contains(kPresentedModel) && kept.contains(kPresentedView)) {
            presentation = Presentation{};
            presentation->model = QString::fromStdString(kept.at(kPresentedModel));
            presentation->shown = QString::fromStdString(kept.at(kPresentedView)).toInt();
        }
        isDrawing = recovered && state.value.properties.contains(kDrawingFileProperty);
    } else if (isRocket) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        QFile design(path);
        auto rocket = design.open(QIODevice::ReadOnly)
                          ? document::ImportOpenRocket(design.readAll().toStdString(), ReadyMotors())
                          : kernel::Result<document::ImportedRocket>::Failure("The file could not be read");
        for (const auto& text : rocket.value.notes) {
            differences << QString::fromStdString(text);
        }
        state = rocket ? kernel::Result<document::DocumentState>::Success(std::move(rocket.value.state))
                       : kernel::Result<document::DocumentState>::Failure(rocket.error);
    } else {
        auto parts = ImportFile(path);
        if (parts && parts.value.features.empty()) {
            return false; // The user changed their mind.
        }
        note = parts.value.note;
        repairs = parts.value.repairs;
        device = std::move(parts.value.device);
        state = parts ? kernel::Result<document::DocumentState>::Success(parts.value.hasSteps ? document::DocumentWithSteps(std::move(parts.value.features))
                                                                                              : document::DocumentOf(std::move(parts.value.features)))
                      : kernel::Result<document::DocumentState>::Failure(parts.error);
        if (parts) {
            AddFileLooks(parts.value, state.value);
        }
        if (device) {
            RecordBoard(state.value, *device, &parts.value, {});
        }
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        if (parts && parts.value.annotated) {
            document::DocumentSession trial; // The annotations need the names of the faces.
            if (trial.LoadState(state.value).ok) {
                const int leftOut = AddFileAnnotations(parts.value, document::BodiesMadeBy(state.value.features), trial);
                note = leftOut > 0 && note.isEmpty() ? LeftOutAnnotations(leftOut) : note;
                state.value.records = trial.ExportState().records;
            }
        }
    }
    std::string deviceError;
    if (const auto text = state.value.properties.find(kDevice); text != state.value.properties.end()) {
        if (auto saved = electronics::ParseDevice(text->second)) {
            device = std::move(saved.value);
            RecordBoard(state.value, *device, nullptr, place);
        } else {
            deviceError = saved.error;
        }
    }
    const QString shownName = recovered ? recovered->name : IsFileAddress(place) ? ShownFile(place) : info.fileName();
    const auto loaded = state ? session_.LoadState(state.value) : document::CommandResult::Failure("Open", state.error);
    QGuiApplication::restoreOverrideCursor();
    if (!loaded.ok) {
        const QString reason = tr("%1 was not opened. %2").arg(shownName, QString::fromStdString(loaded.error));
        Refuse(reason);
        QMessageBox::critical(this, tr("Open"), reason);
        return false;
    }
    QString renaming;
    if (!recovered && (isOwn || isPresentation || isDrawing)) {
        const auto kind = isPresentation                                                         ? package::OwnFile::Presentation
                          : isDrawing                                                             ? package::OwnFile::Drawing
                          : document::KindOf(state.value) == package::Kind::Assembly ? package::OwnFile::Assembly
                                                                                                  : package::OwnFile::Part;
        place = WithNewEnding(file, kind, renaming);
    }

    if (inSketch_) {
        ExitSketchMode();
    }
    presentation_ = std::move(presentation);
    drawingFile_.reset();
    if (isDrawing) {
        BeDrawingFile();
    }
    if (presentation_) {
        session_.AllowOnlyRecord(document::kPresentationRecord);
        presentation_->modelTime = PresentedFileTime();
    }
    const auto property = [&state](const char* name) {
        const auto it = state.value.properties.find(name);
        return it == state.value.properties.end() ? QString() : QString::fromStdString(it->second);
    };
    const QString sheets = property(kDrawing);
    auto drawing = sheets.isEmpty() ? kernel::Result<drawing::Drawing>::Success(commands_->sheets.FreshDrawing())
                                    : drawing::Parse(sheets.toStdString());
    drawing_.Reset(drawing ? std::move(drawing.value) : commands_->sheets.FreshDrawing());
    drawingStarted_ = !sheets.isEmpty();
    if (drawingCanvas_) {
        drawingCanvas_->FitAll();
    }
    const std::string simulationError = LoadSimulation(property(kSimulation).toStdString());
    ResetRender(FromText(property(kRender).toStdString(), place).value_or(RenderSettings{}));
    device_ = std::move(device);
    boardRecord_ = session_.Record(kBoardRecord);
    openEnvironments_.clear();
    isAssembly_ = !property(kAssembly).isEmpty();
    circuitSetup_ = property(kCircuit).toStdString();
    wiring_ = property(kWiring).toStdString();
    aircraftData_ = property(kAircraft).toStdString();
    viewCube_->Unlock();
    sectionTool_->EndSection();
    SetObjectVisibility({});
    const QString view = property(kView);
    viewCube_->ChangeDocumentView(view.isEmpty() ? DocumentView{} : ParseDocumentView(view.toStdString()));
    const QString unknownMaterial = RestoreMaterial(state.value);
    rocket_->SetSetupText(property(kRocketFlight).toStdString());
    documentName_ = recovered ? recovered->name : QFileInfo(NameWithEnding(place)).completeBaseName();
    returnTo_.clear();
    surroundings_.reset();
    exploded_ = ExplodedView::FromText(property(kExploded));
    LeaveExplodedView();
    isReplaceable_ = false;
    documentPath_ = isOwn || isPresentation || isDrawing ? place : QString(); // Saving never overwrites an imported file.
    findChild<DiskChanges*>()->Note(documentPath_);
    SetSheet({});
    if (const QString sheet = QDir::cleanPath(property(kSheet)); !property(kSheet).isEmpty() && !place.isEmpty()) {
        // Never follows a document to another folder or computer.
        const QString whole = QDir(FolderWith(place)).absoluteFilePath(sheet);
        if (QDir::isRelativePath(sheet) && !sheet.startsWith(QLatin1String("..")) && !sheet.contains(QLatin1Char(':'))) {
            SetSheet(whole);
        }
    }
    if (!recovered) {
        AddRecentFile(FileWith(LastingPlaceOf(place).file));
    }
    ShowHome(false);
    ClearError();
    const bool modelMoved = presentation_ && !recovered && presentation_->model != presentation_->savedModel;
    MarkSaved();
    if (recovered || modelMoved || isDraft) {
        isRecovered_ = true;
        findChild<PartParameterController*>()->TabOpened(recoveryKey_, ContentText());
        UpdateDocumentTitle();
    }
    emit DocumentMutated();
    if (drawingFile_) {
        GoToTab(drawingTabIndex_);
    }
    if (presentation_) {
        TurnToShownView(false);
    } else {
        GoHome(false);
    }
    if (const QString changed = BodiesWithAnotherSize(state.value); !changed.isEmpty()) {
        Refuse(tr("Opened %1, but these bodies have another size than when they were saved: %2. "
                  "Check them before you save.")
                   .arg(shownName, changed));
    } else if (const auto lost = drawingFile_ ? LostDrawnModels() : QStringList(); !lost.isEmpty()) {
        Refuse(tr("Opened %1 without some of its views. %2. Right-click the model in the browser to choose another file.")
                   .arg(shownName, lost.join(QStringLiteral(". "))));
    } else if (const auto missing = MissingComponents(); !missing.isEmpty()) {
        Refuse(tr("Opened %1 without some of its parts: %2.").arg(shownName, missing.join(QStringLiteral(", "))));
    } else if (const QString old = FileContents(*this).OldParts(); !old.isEmpty()) {
        Refuse(tr("Opened %1.").arg(shownName) + QLatin1Char(' ') + old);
    } else if (!drawing) {
        Refuse(tr("Opened %1 without its drawing. %2. Saving the document would remove the drawing from the file.")
                   .arg(shownName, QString::fromStdString(drawing.error)));
    } else if (!unknownMaterial.isEmpty()) {
        Refuse(tr("Opened %1, but this version of SPARK3D does not know its material %2. It now has the material Generic, "
                  "so choose another one before you use its mass.")
                   .arg(shownName, unknownMaterial));
    } else if (!simulationError.empty()) {
        Refuse(tr("Opened %1 without its simulations. %2. Saving the document would remove them from the file.")
                   .arg(shownName, QString::fromStdString(simulationError)));
    } else if (!deviceError.empty()) {
        Refuse(tr("Opened %1 without its connectors and components. %2. Saving the document would remove them from the file.")
                   .arg(shownName, QString::fromStdString(deviceError)));
    } else if (!note.isEmpty()) {
        Refuse(note);
    } else if (!differences.isEmpty()) {
        const QString text = tr("Opened %1. Some things differ from the design.").arg(shownName);
        auto* box = new QMessageBox(QMessageBox::Information, tr("Open"), text, QMessageBox::Ok, this);
        box->setObjectName(QStringLiteral("rocketDifferences"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setInformativeText(QStringLiteral("• ") + differences.join(QStringLiteral("\n• ")));
        box->open();
        emit StatusMessage(text);
    } else {
        emit StatusMessage(recovered             ? tr("Recovered %1. Save it to keep the changes.").arg(shownName)
                           : !renaming.isEmpty() ? renaming
                           : repairs.isEmpty()   ? tr("Opened %1").arg(ShownFile(file))
                                                 : tr("Opened %1.").arg(ShownFile(file)) + repairs);
        if (!sheetPath_.isEmpty()) {
            UpdateFromSheet();
        }
    }
    return true;
}

QString DesktopWorkspace::BodiesWithAnotherSize(const document::DocumentState& saved) const {
    QStringList changed;
    for (const auto& [body, volume] : saved.bodyVolumes) {
        const auto now = session_.GetBodyVolume(body);
        if (!now && !leaveOutOnOpen_.empty()) {
            continue; // It belongs to a part that is left out.
        }
        if (!now || std::abs(now.value - volume) > 1.0e-6 * std::max(1.0, std::abs(volume))) {
            changed << QString::fromStdString(body);
        }
    }
    return changed.join(QStringLiteral(", "));
}

} // namespace spark3d::ui::desktop
