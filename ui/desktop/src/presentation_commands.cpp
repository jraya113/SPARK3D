// Presentations: files with views of a part or an assembly that stays in its own file. While one is
// open, the session holds the model, which cannot be changed, and a record with the views.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "render_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/generators/library.hpp"

#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>

#include <algorithm>
#include <array>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using document::PresentationView;
using document::PresentationViews;
using document::kPresentationRecord;

namespace {

document::PresentationCamera ToSaved(const viewport::CameraState& c) {
    return {c.position, c.focalPoint, c.viewUp, c.parallelScale, c.viewAngle, c.parallelProjection};
}

viewport::CameraState FromSaved(const document::PresentationCamera& c) {
    return {c.position, c.focalPoint, c.viewUp, c.parallelScale, c.viewAngle, c.parallelProjection};
}

/// The settings that a presentation has of its own. Everything else comes from the model.
constexpr std::array kOwnProperties{"drawing", "render", "view"};

} // namespace

// --- The file ---

void DesktopWorkspace::OnSaveAsPresentation() {
    if (presentation_) {
        OnSaveAs(); // Another one of the same model
        return;
    }
    if (!OnFinishSketch() || !RequireBodies()) {
        return;
    }
    if (!kCoreCanOpenPickedFiles) {
        Refuse(tr("Presentations can only be made on a computer so far."));
        return;
    }
    if (documentPath_.isEmpty() || IsModified()) {
        QMessageBox question(QMessageBox::Question, tr("Save as Presentation"),
                             tr("A presentation shows the saved file of a model. Save %1 first?").arg(documentName_),
                             QMessageBox::Save | QMessageBox::Cancel, this);
        question.setObjectName(QStringLiteral("saveModelFirst"));
        if (question.exec() != QMessageBox::Save || !OnSave()) {
            return;
        }
    }

    PresentationViews views;
    PresentationView together;
    together.name = tr("Assembled").toStdString();
    together.hidden.assign(hiddenBodies_.begin(), hiddenBodies_.end());
    if (viewport_) {
        together.camera = ToSaved(viewport_->CaptureCameraState());
    }
    int shown = 0;
    if (session_.ListBodies().size() > 1) {
        views.Add(together);
        PresentationView apart = together;
        apart.name = tr("Exploded").toStdString();
        apart.spacing = exploded_.spacing;
        apart.moved = exploded_.moved;
        apart.camera.reset(); // The parts need more room.
        apart.animation = session_.GetAnimation();
        shown = views.Add(std::move(apart));
    } else {
        together.name = tr("View").toStdString();
        together.animation = session_.GetAnimation();
        shown = views.Add(std::move(together));
    }

    const QFileInfo model(documentPath_);
    const QString suggestion = model.absolutePath() + QLatin1Char('/') + model.completeBaseName() + QStringLiteral(".spark3dshow");
    QFileDialog dialog(this, tr("Save as Presentation"), suggestion, tr("SPARK3D Presentations (*.spark3dshow)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("spark3dshow"));
    dialog.selectFile(suggestion);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    const QString file = dialog.selectedFiles().front();
    if (DocumentAt(file)) {
        Refuse(tr("%1 is open in another tab. Close it there first, or choose another name.").arg(QFileInfo(file).fileName()));
        return;
    }
#ifdef SPARK3D_HAS_PDM
    if (!MayWriteTo(file)) {
        return;
    }
#endif
    const document::PresentationFile presentation{document::ComponentFileName(ToPath(documentPath_)), std::move(views), shown, {}};
    if (const auto saved = document::SavePresentation(presentation, ToPath(file)); !saved) {
        Refuse(QString::fromStdString(saved.error));
        return;
    }
    if (OpenInTab(file)) {
        SelectRibbonTabByName(tr("Presentation"));
        emit StatusMessage(tr("Saved the presentation %1. It follows the changes of its model.").arg(documentName_));
    }
}

std::optional<kernel::Result<document::DocumentState>> DesktopWorkspace::LoadPresented(const QString& file, Presentation& presentation) {
    using Out = kernel::Result<document::DocumentState>;
    if (!kCoreCanOpenPickedFiles) {
        // The app may only read the file that the user picked, and the model is in another one.
        return Out::Failure(tr("Presentations can only be opened on a computer so far").toStdString());
    }
    auto read = document::LoadPresentation(ToPath(file));
    if (!read) {
        return Out::Failure(read.error);
    }
    QString model = QString::fromStdString(read.value.model);
    if (!QFileInfo::exists(model)) {
        QMessageBox question(QMessageBox::Question, tr("Open"),
                             tr("The model %1 is not where %2 expects it. Do you want to look for it?")
                                 .arg(QFileInfo(model).fileName(), QFileInfo(file).fileName()),
                             QMessageBox::Yes | QMessageBox::Cancel, this);
        question.setObjectName(QStringLiteral("findModel"));
        if (question.exec() != QMessageBox::Yes) {
            return std::nullopt;
        }
        const QString found = QFileDialog::getOpenFileName(this, tr("Find %1").arg(QFileInfo(model).fileName()),
                                                           QFileInfo(file).absolutePath(), tr("SPARK3D Documents (*.spark3d)"));
        if (found.isEmpty()) {
            return std::nullopt;
        }
        presentation.savedModel = model;
        model = QString::fromStdString(document::ComponentFileName(ToPath(found)));
    } else {
        presentation.savedModel = model;
    }
    presentation.model = model;
    presentation.shown = read.value.shown;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto state = document::LoadDocument(ToPath(model), &components_);
    QGuiApplication::restoreOverrideCursor();
    if (!state) {
        return Out::Failure(tr("Its model %1 cannot be used").arg(QFileInfo(model).fileName()).toStdString() + ": " + state.error);
    }
    std::map<std::string, std::string> kept;
    for (const char* name : {"material", "materialData", "appearance", "view"}) {
        if (auto property = state.value.properties.extract(name)) {
            kept.insert(std::move(property));
        }
    }
    state.value.properties = std::move(kept);
    for (const char* name : kOwnProperties) {
        if (const auto own = read.value.properties.find(name); own != read.value.properties.end()) {
            state.value.properties[name] = own->second;
        }
    }
    state.value.records[std::string(kPresentationRecord)] = document::SerializeViews(read.value.views);
    return state;
}

document::PresentationFile DesktopWorkspace::PresentationToSave(const QString& file, QStringList* left) const {
    const auto state = WholeState(file, left);
    document::PresentationFile out{presentation_->model.toStdString(), PresentedViews(), presentation_->shown, {}};
    for (const char* name : kOwnProperties) {
        if (const auto own = state.properties.find(name); own != state.properties.end()) {
            out.properties[name] = own->second;
        }
    }
    return out;
}

// --- The model ---

QDateTime DesktopWorkspace::PresentedFileTime() const {
    QDateTime newest = QFileInfo(presentation_->model).lastModified();
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == document::FeatureType::Component && !generators::IsLibraryKey(f.componentFile)) {
            const auto time = QFileInfo(QString::fromStdString(f.componentFile)).lastModified();
            newest = time.isValid() ? std::max(newest, time) : newest;
        }
    }
    return newest;
}

void DesktopWorkspace::UpdateFromChangedModel() {
    if (presentation_ && QFileInfo::exists(presentation_->model) && PresentedFileTime() != presentation_->modelTime) {
        OnUpdatePresentation();
    }
}

void DesktopWorkspace::OnUpdatePresentation() {
    if (!RequirePresentation()) {
        return;
    }
    const QString name = QFileInfo(presentation_->model).fileName();
    const bool wasModified = IsModified();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto state = document::LoadDocument(ToPath(presentation_->model), &components_);
    document::CommandResult loaded = document::CommandResult::Failure("Update", state.error);
    if (state) {
        state.value.records[std::string(kPresentationRecord)] = session_.Record(kPresentationRecord);
        loaded = session_.LoadState(state.value);
    }
    QGuiApplication::restoreOverrideCursor();
    if (!loaded.ok) {
        Refuse(tr("The presentation still shows the older model, because %1 cannot be used. %2.").arg(name, QString::fromStdString(loaded.error)));
        return;
    }
    session_.AllowOnlyRecord(kPresentationRecord);
    presentation_->modelTime = PresentedFileTime();
    RestoreMaterial(state.value);
    savedMaterial_ = activeMaterial_;
    savedAppearanceId_ = activeAppearanceId_;
    if (!wasModified) {
        savedContentId_ = session_.ContentId();
    }
    ClearError();
    emit DocumentMutated();
    if (const auto missing = MissingComponents(); !missing.isEmpty()) {
        Refuse(tr("Updated the model without some of its parts: %1.").arg(missing.join(QStringLiteral(", "))));
    } else {
        emit StatusMessage(tr("The presentation shows %1 as it was saved last.").arg(name));
    }
}

void DesktopWorkspace::OnOpenPresentedModel() {
    if (RequirePresentation()) {
        OpenInTab(QString(presentation_->model));
    }
}

bool DesktopWorkspace::RequirePresentation() {
    if (!presentation_) {
        Refuse(tr("Choose Save as Presentation first. This works in a presentation only."));
    }
    return presentation_.has_value();
}

void DesktopWorkspace::ShowUsableTabs() {
    const bool all = !presentation_;
    materialCombo_->setEnabled(all);
    appearanceCombo_->setEnabled(all);
    if (viewport_) {
        viewport_->SetDatumsVisible(all && !inSketch_); // Axes and work planes are for building the model.
    }
    const QStringList usable{tr("Presentation"), tr("Drawing"), tr("Render"), tr("Inspect"), tr("View"), tr("PDM")};
    if (!all && !usable.contains(TabName(ribbon_->currentIndex()))) {
        SelectRibbonTabByName(tr("Presentation"));
    }
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (i == sheetAnnotateTabIndex_ || (i == modelAnnotateTabIndex_ && drawingShown_)) {
            continue; // ShowDrawingTabs decides about these.
        }
        const bool shows = all || usable.contains(TabName(i));
        if (ribbon_->isTabVisible(i) != shows) {
            ribbon_->setTabVisible(i, shows);
        }
    }
}

// --- The views ---

PresentationViews DesktopWorkspace::PresentedViews() const {
    return document::ParseViews(session_.Record(kPresentationRecord)).value;
}

bool DesktopWorkspace::StoreViews(const PresentationViews& views, const QString& success) {
    auto text = document::SerializeViews(views);
    if (text == session_.Record(kPresentationRecord)) {
        return true;
    }
    return Report(session_.SetRecord(kPresentationRecord, std::move(text)), success);
}

void DesktopWorkspace::TakeShownView() {
    const auto views = PresentedViews();
    if (views.views.empty()) {
        return;
    }
    const auto* view = views.Find(presentation_->shown);
    if (!view) {
        view = &views.views.front(); // It was deleted, or undone.
        presentation_->shown = view->id;
    }
    exploded_ = {true, view->spacing, view->moved, view->trails};
    hiddenBodies_ = {view->hidden.begin(), view->hidden.end()};
}

bool DesktopWorkspace::StoreShownView(const QString& success) {
    auto views = PresentedViews();
    auto* view = views.Find(presentation_->shown);
    if (!view) {
        return false;
    }
    view->spacing = exploded_.spacing;
    view->moved = exploded_.moved;
    view->trails = exploded_.trails;
    view->hidden.assign(hiddenBodies_.begin(), hiddenBodies_.end());
    return StoreViews(views, success);
}

void DesktopWorkspace::TurnToShownView(bool animate) {
    if (!viewport_) {
        return;
    }
    const auto views = PresentedViews();
    const auto* view = views.Find(presentation_->shown);
    if (!view || !view->camera) {
        GoHome(animate);
        return;
    }
    viewport_->FinishTurn();
    viewport_->TurnTo(InProjection(FromSaved(*view->camera)), animate);
}

void DesktopWorkspace::ShowView(int id, bool animate) {
    if (!presentation_) {
        return;
    }
    presentation_->shown = id;
    LeaveDrawing();
    RefreshFromDocument();
    TurnToShownView(animate && viewOptions_.animate);
    if (const auto views = PresentedViews(); const auto* view = views.Find(presentation_->shown)) {
        emit StatusMessage(tr("This is %1.").arg(QString::fromStdString(view->name)));
    }
}

void DesktopWorkspace::OnNewView() {
    if (!RequirePresentation()) {
        return;
    }
    auto views = PresentedViews();
    const auto* shown = views.Find(presentation_->shown);
    if (!shown) {
        return;
    }
    PresentationView view = *shown;
    view.name = views.FreeName(tr("View").toStdString());
    view.animation = {};
    if (viewport_) {
        view.camera = ToSaved(viewport_->CaptureCameraState());
    }
    const QString name = QString::fromStdString(view.name);
    const int before = std::exchange(presentation_->shown, views.Add(std::move(view)));
    if (!StoreViews(views, tr("Added %1. What you change now belongs to this view.").arg(name))) {
        presentation_->shown = before;
    }
}

void DesktopWorkspace::OnSaveViewCamera() {
    if (!RequirePresentation() || !viewport_) {
        return;
    }
    auto views = PresentedViews();
    if (auto* view = views.Find(presentation_->shown)) {
        view->camera = ToSaved(viewport_->CaptureCameraState());
        const QString name = QString::fromStdString(view->name);
        StoreViews(views, tr("%1 is seen from here now.").arg(name));
    }
}

void DesktopWorkspace::RenameView(int id, const QString& name) {
    auto views = PresentedViews();
    auto* view = views.Find(id);
    if (!view || name.isEmpty()) {
        RefreshFromDocument(); // Shows the old name again.
        return;
    }
    view->name = name.toStdString();
    StoreViews(views, tr("Renamed to %1.").arg(name));
}

void DesktopWorkspace::DeleteView(int id) {
    auto views = PresentedViews();
    const auto at = std::find_if(views.views.begin(), views.views.end(), [id](const auto& view) { return view.id == id; });
    if (at == views.views.end()) {
        return;
    }
    if (views.views.size() == 1) {
        Refuse(tr("A presentation needs at least one view."));
        return;
    }
    const QString name = QString::fromStdString(at->name);
    views.views.erase(at);
    if (StoreViews(views, tr("Deleted %1. Undo brings it back.").arg(name)) && id == presentation_->shown) {
        TurnToShownView(viewOptions_.animate);
    }
}

document::Animation DesktopWorkspace::CurrentAnimation() const {
    if (!presentation_) {
        return session_.GetAnimation();
    }
    const auto views = PresentedViews();
    const auto* view = views.Find(presentation_->shown);
    return view ? view->animation : document::Animation{};
}

bool DesktopWorkspace::StoreAnimation(const document::Animation& animation) {
    if (!presentation_) {
        return Report(session_.SetAnimation(animation), tr("The document keeps the animation."));
    }
    auto views = PresentedViews();
    auto* view = views.Find(presentation_->shown);
    if (!view) {
        return false;
    }
    view->animation = animation;
    return StoreViews(views, tr("This view keeps the animation."));
}

} // namespace spark3d::ui::desktop
