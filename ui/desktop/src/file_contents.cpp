// Several documents in one file: choosing one, taking parts in, and saving all of them.
#include "file_contents.hpp"

#include "app_options.hpp"
#include "document_address.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "picked_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::ContainedDocument;

/// The name of the same place after `from` moved to `to`. Empty when it is somewhere else.
QString Moved(const QString& address, const QString& from, const QString& to) {
    if (address == from) {
        return to;
    }
    return address.startsWith(from + QLatin1Char('/')) ? to + address.mid(from.size()) : QString();
}

std::vector<ContainedDocument> ModelsIn(const QString& file) {
    auto contents = document::ListContents(document::ComponentFileName(ToPath(file)));
    std::erase_if(contents.value, [](const auto& each) { return each.kind != package::Kind::Part && each.kind != package::Kind::Assembly; });
    return std::move(contents.value);
}

} // namespace

bool DesktopWorkspace::FileContents::MayChange([[maybe_unused]] const QString& file) const {
#ifdef SPARK3D_HAS_PDM
    return workspace_.MayWriteTo(file);
#else
    return true;
#endif
}

QStringList DesktopWorkspace::FileContents::OpenIn(const QString& file, bool onlyModified) const {
    const QString wanted = WholeAddress(FileWith(file));
    QStringList found;
    for (const auto& open : workspace_.OpenFiles(onlyModified)) {
        if (WholeAddress(FileWith(open)) == wanted) {
            found << open;
        }
    }
    return found;
}

// --- Choosing a model ---

std::optional<QString> DesktopWorkspace::FileContents::ChooseIn(const QString& title, const std::vector<ContainedDocument>& models, bool canChooseOther) const {
    QDialog dialog(&workspace_);
    dialog.setObjectName(QStringLiteral("chooseDocument"));
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    const QString file = QFileInfo(FileWith(QString::fromStdString(models.front().file))).fileName();
    layout->addWidget(new QLabel(tr("%1 has several parts and assemblies. Choose one:").arg(file), &dialog));
    auto* list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("documentsInFile"));
    for (const auto& model : models) {
        const bool isAssembly = model.kind == package::Kind::Assembly;
        list->addItem(new QListWidgetItem(MakeCadIcon(isAssembly ? QStringLiteral("assembly") : QStringLiteral("part"), 16), QString::fromStdString(model.name)));
    }
    list->setCurrentRow(0);
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    bool other = false;
    if (canChooseOther) {
        auto* button = buttons->addButton(tr("Another File..."), QDialogButtonBox::ActionRole);
        button->setObjectName(QStringLiteral("chooseOtherFile"));
        connect(button, &QPushButton::clicked, &dialog, [&]() {
            other = true;
            dialog.accept();
        });
    }
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    return other ? QString() : QString::fromStdString(models[static_cast<std::size_t>(std::max(0, list->currentRow()))].file);
}

QString DesktopWorkspace::FileContents::AskForModel(const QString& title, const QString& beside) const {
    if (const QString file = CorePath(beside); !file.isEmpty() && !IsFileAddress(file)) {
        auto models = ModelsIn(file);
        const auto own = CoreName(workspace_.documentPath_);
        std::erase_if(models, [&](const auto& each) { return each.file == own; });
        const bool isOnlyThat = models.size() == 1 && models.front().file == CoreName(beside);
        if (!models.empty() && !isOnlyThat) {
            const auto chosen = ChooseIn(title, models, true);
            if (!chosen || !chosen->isEmpty()) {
                return chosen.value_or(QString());
            }
        }
    }
    const QString picked = files::OpenFileName(&workspace_, title, FolderToSuggest(beside), ModelFilter());
    if (picked.isEmpty()) {
        return {};
    }
    const QString& own = workspace_.documentPath_;
    const bool isHere = !own.isEmpty() && picked == LastingPlaceOf(FileWith(own)).file;
    const auto linked = isHere ? kernel::Result<QString>::Success(CorePath(FileWith(own))) : FileToLink(picked);
    if (!linked) {
        workspace_.Refuse(QString::fromStdString(linked.error));
        return {};
    }
    const QString& file = linked.value;
    const auto models = ModelsIn(file);
    return models.size() > 1 ? ChooseIn(title, models, false).value_or(QString()) : file;
}

// --- Placing a part ---

std::optional<QString> DesktopWorkspace::FileContents::PlaceToUse(const QString& chosen) const {
    const QString& own = workspace_.documentPath_;
    const bool isHere = !own.isEmpty() && WholeAddress(FileWith(chosen)) == WholeAddress(FileWith(own));
    if (isHere || workspace_.byTouch_) {
        return chosen;
    }
    if (IsInVault(chosen)) {
        return chosen; // The vault looks after its versions, which a copy would lose.
    }
    auto options = LoadAppOptions();
    if (options.placing == Placing::Ask) {
        QMessageBox box(QMessageBox::Question, tr("Place Component"),
                        tr("Put a copy of %1 into the file of this assembly?").arg(QFileInfo(chosen).completeBaseName()), QMessageBox::Cancel, &workspace_);
        box.setObjectName(QStringLiteral("copyOrLink"));
        box.setInformativeText(tr("With a copy, one file holds everything. Link a part that other assemblies use too: it stays in its own file, "
                                  "and all of them can take over its changes."));
        auto* copy = box.addButton(tr("Copy into This File"), QMessageBox::AcceptRole);
        copy->setObjectName(QStringLiteral("placeCopy"));
        auto* link = box.addButton(tr("Link"), QMessageBox::ActionRole);
        link->setObjectName(QStringLiteral("placeLink"));
        auto* always = new QCheckBox(tr("Always do this"), &box);
        always->setToolTip(tr("Application Options has this choice on its Assembly tab"));
        box.setCheckBox(always);
        box.setDefaultButton(copy);
        box.exec();
        if (box.clickedButton() != copy && box.clickedButton() != link) {
            return std::nullopt;
        }
        options.placing = box.clickedButton() == copy ? Placing::Copy : Placing::Link;
        if (always->isChecked()) {
            SaveAppOptions(options);
        }
    }
    if (options.placing == Placing::Link) {
        return chosen;
    }
    const QString copied = CopyHere(chosen);
    return copied.isEmpty() ? std::nullopt : std::optional(copied);
}

QString DesktopWorkspace::FileContents::CopyHere(const QString& chosen) const {
    if (workspace_.documentPath_.isEmpty() && !workspace_.OnSave()) {
        return {}; // There is no file yet that could take it.
    }
    const QString file = CorePath(FileWith(workspace_.documentPath_));
    if (file.isEmpty() || !MayChange(file)) {
        return {};
    }
    const auto from = document::ComponentFileName(ToPath(chosen));
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto copied = Change<document::CopiedDocuments>(file, [&](const std::string& path) {
        return document::CopyInto(path, {from}, [](const std::string& linked) { return !IsInVault(QString::fromStdString(linked)); });
    });
    QGuiApplication::restoreOverrideCursor();
    if (!copied) {
        workspace_.Refuse(QString::fromStdString(copied.error));
        return {};
    }
    return QString::fromStdString(copied.value.places.at(from));
}

// --- Saving ---

QString DesktopWorkspace::FileContents::PlaceOfDrawing() const {
    const auto& sources = workspace_.drawing_.Get().sources;
    const QString model = PresentFile(sources.empty() ? workspace_.drawingFile_->latest : QString::fromStdString(sources.front().file));
    if (model.isEmpty() || (!CoreCanOpen(FileWith(model)) && PickedOf(model).isEmpty()) || !IsThere(model)) {
        return {};
    }
    return NewPlaceIn(model, package::Kind::Drawing, QFileInfo(model).completeBaseName());
}

bool DesktopWorkspace::FileContents::SaveOthers() const {
    bool all = true;
    for (const auto& path : OpenIn(workspace_.documentPath_, true)) {
        if (const auto open = workspace_.DocumentAt(path); open && open != workspace_.shown_) {
            all = workspace_.WithDocument(open, [&]() { return workspace_.SaveTo(path); }) && all;
        }
    }
    return all;
}

bool DesktopWorkspace::FileContents::SaveAsOther(const QString& file) const {
    const QString before = workspace_.documentPath_;
    const QString own = CorePath(FileWith(before));
    const bool isSame = !own.isEmpty() && WholeAddress(own) == WholeAddress(file);
    if (isSame && !IsInsideFile(before)) {
        return workspace_.SaveTo(before);
    }
    if (isSame || (IsThere(CorePath(file)) && !OpenIn(file, false).isEmpty())) {
        workspace_.Refuse(tr("%1 is open in another tab. Close its documents first, or choose another name.").arg(NameWithEnding(file)));
        return false;
    }
    const PickedFile target(file); // What is in it now. A new file is empty or not there.
    const bool isThere = QFileInfo(target.ReadablePath()).size() > 0;
    const auto count = [](const QString& each) { return IsFileAddress(each) ? 0U : package::DocumentsIn(ToPath(each)).size(); };
    const auto old = count(target.ReadablePath());
    if (count(own) < 2 && old < 2) {
        return workspace_.SaveTo(file);
    }
    if (!MayChange(file)) {
        return false;
    }
    const auto from = document::ComponentFileName(ToPath(own));
    const bool withOthers = count(own) > 1 && !IsInsideFile(before);
    // The other documents come first, so that the shown one finds them. It is written last, as it is now.
    const auto ready = !withOthers && !isThere ? kernel::Result<bool>::Success(true) : Change<bool>(file, [&](const std::string& to) {
        return withOthers ? document::CopyFile(from, to) : document::KeepOnlyMain(to);
    });
    if (!ready) {
        workspace_.Refuse(QString::fromStdString(ready.error));
        return false;
    }
    if (!workspace_.SaveTo(file)) {
        return false;
    }
    if (!withOthers && (workspace_.drawingFile_ || workspace_.presentation_)) {
        return true; // They show the model where it is.
    }
    const auto packed = Change<document::CopiedDocuments>(CorePath(file), [&](const std::string& to) {
        return document::PackLinks(to, [&](const std::string& linked) { return package::FileOf(ToPath(QString::fromStdString(linked))) == ToPath(own); });
    });
    if (!packed) {
        workspace_.Refuse(QString::fromStdString(packed.error));
        return false;
    }
    if (packed.value.places.empty()) {
        return true;
    }
    // From here on, the document uses the parts of its new file.
    const auto camera = workspace_.viewport_ ? std::optional(workspace_.viewport_->CaptureCameraState()) : std::nullopt;
    const bool read = workspace_.ReadDocument(file, nullptr);
    if (read && camera) {
        workspace_.viewport_->RestoreCameraState(*camera);
    }
    return read;
}

// --- Documents with another address ---

void DesktopWorkspace::FileContents::TakeNewLinks(const QString& from, const QString& to) const {
    auto& w = workspace_;
    std::map<std::pair<std::string, std::string>, std::vector<std::string>> parts;
    for (const auto& f : w.session_.ListFeatures()) {
        if (f.component && !Moved(QString::fromStdString(f.componentFile), from, to).isEmpty()) {
            parts[{f.componentFile, f.componentConfiguration}].push_back(f.id);
        }
    }
    const auto& sources = w.drawing_.Get().sources;
    const bool isDrawn = w.drawingFile_ && std::any_of(sources.begin(), sources.end(), [&](const auto& source) {
        return !Moved(QString::fromStdString(source.file), from, to).isEmpty();
    });
    const QString model = w.presentation_ ? Moved(w.presentation_->model, from, to) : QString();
    if (parts.empty() && !isDrawn && model.isEmpty()) {
        return;
    }
    if (!w.IsModified()) {
        static_cast<void>(w.ReadDocument(w.documentPath_, nullptr)); // The file has the new links.
        return;
    }
    for (const auto& [part, ids] : parts) {
        const QString file = Moved(QString::fromStdString(part.first), from, to);
        static_cast<void>(w.session_.ReplaceComponents(ids, w.components_.Load(file.toStdString(), part.second)));
    }
    if (isDrawn) {
        for (auto& [id, drawn] : w.drawingFile_->models) {
            const QString now = Moved(drawn.file, from, to);
            drawn.file = now.isEmpty() ? drawn.file : now;
        }
        w.drawingCanvas_->Edit(tr("Move File"), [&](drawing::Drawing& drawing, drawing::Sheet&) {
            for (auto& source : drawing.sources) {
                const QString now = Moved(QString::fromStdString(source.file), from, to);
                source.file = now.isEmpty() ? source.file : now.toStdString();
            }
        });
    }
    if (!model.isEmpty()) {
        w.presentation_->model = model;
    }
}

} // namespace spark3d::ui::desktop
