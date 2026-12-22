#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "model_files.hpp"
#include "parameter_dialog.hpp"
#include "render_settings.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QMessageBox>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <memory>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kMaterial = "material";
constexpr const char* kAppearance = "appearance";
constexpr const char* kDrawing = "drawing";
constexpr const char* kRender = "render";
constexpr const char* kDevice = "device";
constexpr const char* kCircuit = "circuit";
constexpr const char* kView = "view";
constexpr const char* kSheet = "parameterSheet";
constexpr const char* kExploded = "explodedView";

QString DocumentFilter() {
    return DesktopWorkspace::tr("SPARK3D Documents (*.spark3d)");
}

/// Selects the entry whose text or data is `value`. Leaves the choice alone when there is none.
void Choose(QComboBox* choice, const QString& value) {
    const int byData = choice->findData(value);
    const int index = byData >= 0 ? byData : choice->findText(value);
    if (index >= 0) {
        choice->setCurrentIndex(index);
    }
}

} // namespace

bool DesktopWorkspace::IsModified() const {
    return session_.ContentId() != savedContentId_ || drawing_.ContentId() != savedDrawingId_ || activeMaterialName_ != savedMaterialName_ ||
           activeAppearanceId_ != savedAppearanceId_ || circuitSetup_ != savedCircuitSetup_ || sheetPath_ != savedSheetPath_ ||
           *render_ != *savedRender_ || exploded_.ToText() != savedExploded_ || documentView_ != savedDocumentView_ || SketchHasChanges();
}

void DesktopWorkspace::MarkSaved() {
    savedContentId_ = session_.ContentId();
    savedDrawingId_ = drawing_.ContentId();
    savedMaterialName_ = activeMaterialName_;
    savedAppearanceId_ = activeAppearanceId_;
    savedCircuitSetup_ = circuitSetup_;
    savedDocumentView_ = documentView_;
    savedSheetPath_ = sheetPath_;
    savedRender_ = render_;
    savedExploded_ = exploded_.ToText();
    UpdateDocumentTitle();
}

void DesktopWorkspace::UpdateDocumentTitle() {
    const QString title = documentName_ + (IsModified() ? QStringLiteral(" *") : QString());
    activeDocTab_->setText(title);
    titleLabel_->setText(tr("%1  -  SPARK3D").arg(title));
    if (title != documentTitle_) {
        documentTitle_ = title;
        emit DocumentTitleChanged(title);
    }
}

bool DesktopWorkspace::ConfirmDiscard() {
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
    return answer == QMessageBox::Discard;
}

bool DesktopWorkspace::StartNewDocument(const QString& name) {
    if (!ConfirmDiscard()) {
        return false;
    }
    if (inSketch_) {
        ExitSketchMode();
    }
    session_.Reset();
    SetSheet({});
    drawing_.Reset(FreshDrawing());
    ResetRender({});
    device_.reset();
    circuitSetup_.clear();
    viewLock_.reset();
    ChangeDocumentView(NewDocumentView(viewOptions_));
    materialCombo_->setCurrentIndex(0);
    documentPath_.clear();
    returnTo_.clear();
    exploded_ = {};
    LeaveExplodedView();
    documentName_ = name.arg(++docCounter_);
    ShowHome(false);
    ClearError();
    MarkSaved();
    emit DocumentMutated();
    GoHome(false);
    emit StatusMessage(tr("Started %1.").arg(documentName_));
    return true;
}

bool DesktopWorkspace::OnSave() {
    if (!OnFinishSketch()) {
        return false; // A file without the drawn changes would look saved.
    }
    return documentPath_.isEmpty() ? OnSaveAs() : SaveTo(documentPath_);
}

bool DesktopWorkspace::OnSaveAs() {
    if (!OnFinishSketch()) {
        return false;
    }
    const QString suggestion = documentPath_.isEmpty() ? documentName_ + QStringLiteral(".spark3d") : documentPath_;
    QFileDialog dialog(this, tr("Save Document"), suggestion, DocumentFilter());
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    // The dialog adds the extension itself, so that it can ask before replacing that very file.
    dialog.setDefaultSuffix(QStringLiteral("spark3d"));
    dialog.selectFile(suggestion);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return false;
    }
    return SaveTo(dialog.selectedFiles().front());
}

bool DesktopWorkspace::SaveTo(const QString& file) {
    auto state = session_.ExportState();
    state.properties[kMaterial] = activeMaterialName_.toStdString();
    state.properties[kAppearance] = activeAppearanceId_.toStdString();
    // A document whose drawing was never used stays free of it.
    if (const auto text = drawing::Serialize(drawing_.Get()); text != drawing::Serialize(FreshDrawing())) {
        state.properties[kDrawing] = text;
    }
    QStringList left;
    if (*render_ != RenderSettings{}) {
        state.properties[kRender] = ToText(*render_, file, &left);
    }
    if (const QString exploded = exploded_.ToText(); !exploded.isEmpty()) {
        state.properties[kExploded] = exploded.toStdString();
    }
    if (device_) {
        state.properties[kDevice] = electronics::Serialize(*device_);
    }
    if (!circuitSetup_.empty()) {
        state.properties[kCircuit] = circuitSetup_;
    }
    if (documentView_ != DocumentView{}) {
        state.properties[kView] = Serialize(documentView_);
    }
    const QString sheet = SheetBeside(file);
    if (!sheet.isEmpty()) {
        state.properties[kSheet] = sheet.toStdString();
    }
    const auto saved = document::SaveDocument(state, ToPath(file));
    if (!saved) {
        const QString reason = QString::fromStdString(saved.error);
        Refuse(reason);
        QMessageBox::critical(this, tr("Save"), reason);
        return false;
    }
    documentPath_ = file;
    documentName_ = QFileInfo(file).completeBaseName();
    AddRecentFile(file);
    ClearError();
    MarkSaved();
    RefreshDrawing(); // The title block shows the name of the document.
    if (!left.isEmpty()) {
        emit StatusMessage(tr("Saved %1. It does not remember these files of the Render tab, because they are in another folder: %2. "
                              "Put them into the folder of the document and choose them again.")
                               .arg(file, left.join(QStringLiteral(", "))));
        return true;
    }
    emit StatusMessage(sheetPath_.isEmpty() || !sheet.isEmpty()
                           ? tr("Saved %1").arg(file)
                           : tr("Saved %1. It does not remember its spreadsheet, because that is in another folder. "
                                "Put both into one folder and link it again.")
                                 .arg(file));
    return true;
}

void DesktopWorkspace::OnOpen() {
    if (!ConfirmDiscard()) {
        return;
    }
    const QString file = QFileDialog::getOpenFileName(this, tr("Open"), QString(), OpenFilter(true));
    if (!file.isEmpty()) {
        OpenFile(file);
    }
}

bool DesktopWorkspace::OpenFile(const QString& file) {
    const QFileInfo info(file);
    const bool isOwn = info.suffix().compare(QStringLiteral("spark3d"), Qt::CaseInsensitive) == 0;
    kernel::Result<document::DocumentState> state;
    QString note;
    std::optional<electronics::Device> device;
    if (isOwn) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        state = document::LoadDocument(ToPath(file), &components_);
    } else {
        auto parts = ImportFile(file);
        if (parts && parts.value.features.empty()) {
            return false; // The user changed their mind.
        }
        note = parts.value.note;
        device = std::move(parts.value.device);
        state = parts ? kernel::Result<document::DocumentState>::Success(DocumentOf(std::move(parts.value.features)))
                      : kernel::Result<document::DocumentState>::Failure(parts.error);
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    }
    const auto loaded = state ? session_.LoadState(state.value) : document::CommandResult::Failure("Open", state.error);
    QGuiApplication::restoreOverrideCursor();
    if (!loaded.ok) {
        const QString reason = tr("%1 was not opened. %2").arg(info.fileName(), QString::fromStdString(loaded.error));
        Refuse(reason);
        QMessageBox::critical(this, tr("Open"), reason);
        return false;
    }

    if (inSketch_) {
        ExitSketchMode();
    }
    const auto property = [&state](const char* name) {
        const auto it = state.value.properties.find(name);
        return it == state.value.properties.end() ? QString() : QString::fromStdString(it->second);
    };
    const QString sheets = property(kDrawing);
    auto drawing = sheets.isEmpty() ? kernel::Result<drawing::Drawing>::Success(FreshDrawing())
                                    : drawing::Parse(sheets.toStdString());
    drawing_.Reset(drawing ? std::move(drawing.value) : FreshDrawing());
    ResetRender(FromText(property(kRender).toStdString(), file).value_or(RenderSettings{}));
    std::string deviceError;
    if (const QString text = property(kDevice); !text.isEmpty()) {
        if (auto saved = electronics::ParseDevice(text.toStdString())) {
            device = std::move(saved.value);
        } else {
            deviceError = saved.error;
        }
    }
    device_ = std::move(device);
    circuitSetup_ = property(kCircuit).toStdString();
    viewLock_.reset();
    const QString view = property(kView);
    ChangeDocumentView(view.isEmpty() ? DocumentView{} : ParseDocumentView(view.toStdString()));
    materialCombo_->setCurrentIndex(0);
    Choose(materialCombo_, property(kMaterial));
    Choose(appearanceCombo_, property(kAppearance));
    documentName_ = info.completeBaseName();
    returnTo_.clear();
    exploded_ = ExplodedView::FromText(property(kExploded));
    LeaveExplodedView();
    documentPath_ = isOwn ? file : QString(); // Saving never overwrites an imported file.
    SetSheet({});
    if (const QString sheet = QDir::cleanPath(property(kSheet)); !property(kSheet).isEmpty()) {
        // Never follows a document to another folder or computer.
        const QString whole = info.absoluteDir().absoluteFilePath(sheet);
        if (QDir::isRelativePath(sheet) && !sheet.startsWith(QLatin1String("..")) && !sheet.contains(QLatin1Char(':'))) {
            SetSheet(whole);
        }
    }
    AddRecentFile(file);
    ShowHome(false);
    ClearError();
    MarkSaved();
    emit DocumentMutated();
    GoHome(false);
    if (const QString changed = BodiesWithAnotherSize(state.value); !changed.isEmpty()) {
        Refuse(tr("Opened %1, but these bodies have another size than when they were saved: %2. "
                  "Check them before you save.")
                   .arg(info.fileName(), changed));
    } else if (const auto missing = MissingComponents(); !missing.isEmpty()) {
        Refuse(tr("Opened %1 without some of its parts: %2.").arg(info.fileName(), missing.join(QStringLiteral(", "))));
    } else if (!drawing) {
        Refuse(tr("Opened %1 without its drawing. %2. Saving the document would remove the drawing from the file.")
                   .arg(info.fileName(), QString::fromStdString(drawing.error)));
    } else if (!deviceError.empty()) {
        Refuse(tr("Opened %1 without its connectors and components. %2. Saving the document would remove them from the file.")
                   .arg(info.fileName(), QString::fromStdString(deviceError)));
    } else if (!note.isEmpty()) {
        Refuse(note);
    } else {
        emit StatusMessage(tr("Opened %1").arg(file));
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
        if (!now || std::abs(now.value - volume) > 1.0e-6 * std::max(1.0, std::abs(volume))) {
            changed << QString::fromStdString(body);
        }
    }
    return changed.join(QStringLiteral(", "));
}

} // namespace spark3d::ui::desktop
