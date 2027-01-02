#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "company_rules.hpp"
#include "document_address.hpp"
#include "document_tiles.hpp"
#include "drawing_file_models.hpp"
#include "file_path.hpp"
#include "model_files.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "pdm_commands.hpp"
#include "pdm_copies.hpp"
#include "pdm_page.hpp"
#include "pdm_touch_window.hpp"
#include "ribbon_builder.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/generators/library.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFrame>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolButton>
#include <QUrl>

#include <algorithm>

namespace spark3d::ui::desktop {

using services::pdm::Workspace;

void DesktopWorkspace::BuildPdmTab() {
    TakeVaultPartsFromFiles(); // Also for documents that are opened without the page
    const auto ribbon = MakePdmRibbon(this, [this](PdmCommand command) { RunPdm(static_cast<int>(command)); });
    pdmTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, ribbon.groups), tr("Spark Vault"));
    for (const auto& [button, command] : ribbon.buttons) {
        pdmButtons_.emplace_back(button, static_cast<int>(command));
    }
    UpdatePdmButtons();
}

void DesktopWorkspace::UpdatePdmButtons() {
    for (const auto& [button, command] : pdmButtons_) {
        const auto wanted = static_cast<PdmCommand>(command);
        const bool needsDocument = wanted == PdmCommand::AddDocument || wanted == PdmCommand::Place || wanted == PdmCommand::ShareView;
        button->setEnabled(pdmPage_ ? pdmPage_->Can(wanted) && !(atHome_ && needsDocument) : wanted == PdmCommand::Connect);
    }
}

void DesktopWorkspace::RunPdm(int command) {
    if (byTouch_) {
        ShowPdmByTouch();
        return;
    }
    ribbon_->setCurrentIndex(pdmTabIndex_);
    ShowPdm(true);
    ClearError();
    pdmPage_->Do(static_cast<PdmCommand>(command));
}

void DesktopWorkspace::ShowPdmByTouch() {
    if (!pdmPage_) {
        MakePdmPage();
        pdmPage_->hide();
    }
    if (!pdmTouchWindow_) {
        pdmTouchWindow_ = new PdmTouchWindow(*pdmPage_, window());
    }
    ClearError();
    pdmTouchWindow_->Open();
}

void DesktopWorkspace::LeavePdmByTouch() {
    if (pdmTouchWindow_) {
        pdmTouchWindow_->GiveBack(viewportHost_);
    }
}

void DesktopWorkspace::MakePdmPage() {
    PdmHost host;
#ifdef Q_OS_ANDROID
    // A file that was picked in Android has no folder, and the vault needs one to work from.
    host.documentFile = [this]() { return documentPath_.contains(QLatin1String("://")) ? QString() : documentPath_; };
#else
    host.documentFile = [this]() { return documentPath_; };
#endif
    host.isModified = [this]() { return IsModified(); };
#ifdef Q_OS_ANDROID
    host.save = [this]() {
        if (!documentPath_.isEmpty() && !documentPath_.contains(QLatin1String("://"))) {
            return OnSave();
        }
        bool ok = false;
        const QString name = QInputDialog::getText(pdmPage_, tr("Add This Document"), tr("Name of the file in the vault"), QLineEdit::Normal,
                                                   documentName_, &ok).trimmed();
        if (!ok || name.isEmpty() || !OnFinishSketch()) {
            return false;
        }
        if (const auto problem = services::pdm::NameProblem(name.toStdString())) {
            Refuse(QString::fromStdString(*problem));
            emit pdmPage_->Refused(QString::fromStdString(*problem));
            return false;
        }
        const QDir folder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/For the vault"));
        return folder.mkpath(QStringLiteral(".")) && SaveTo(folder.filePath(WithEndingOfNew(name)));
    };
#else
    host.save = [this]() { return documentPath_.isEmpty() ? OnSaveAs() : OnSave(); };
#endif
    host.newName = [this]() { return documentName_; };
    host.withEnding = [](const QString& name) { return WithEndingOfNew(name); };
    host.saveAs = [this](const QString& file) { return OnFinishSketch() && SaveTo(file); };
    host.usedFiles = [this]() { return FilesItUses(); };
    host.open = [this](const QString& file) {
        const QString pattern = QStringLiteral("*.") + QFileInfo(file).suffix().toLower();
        if (!OpenFilter(true).contains(pattern, Qt::CaseInsensitive)) {
            // Never starts a file that someone else put into the vault. It could be a program.
#ifdef Q_OS_ANDROID
            emit pdmPage_->Refused(tr("Spark Designer cannot open %1.").arg(QFileInfo(file).fileName()));
            return;
#endif
            QDesktopServices::openUrl(QUrl::fromLocalFile(FolderWith(file)));
            emit StatusMessage(tr("Spark Designer cannot open %1. This is its folder.").arg(QFileInfo(file).fileName()));
            return;
        }
        if (OpenInTab(file) && byTouch_ && pdmTouchWindow_) {
            pdmTouchWindow_->hide(); // Shows the model
        }
    };
    host.place = [this](const QString& file) {
        LeaveDrawing();
        placeAgain_ = {document::ComponentFileName(ToPath(file)), {}};
        if (byTouch_ && pdmTouchWindow_) {
            pdmTouchWindow_->hide();
        }
        ParameterDialog::RunCommand(this, [this]() { OnPlaceComponent(); });
    };
    host.openFiles = [this](bool onlyModified) { return OpenFiles(onlyModified); };
    host.saveFile = [this](const QString& file) {
        const auto open = DocumentAt(file);
        return !open || WithDocument(open, [this]() { return !IsModified() || OnSave(); });
    };
    host.reload = [this](const QString& from, const QString& file) {
        if (const auto open = DocumentAt(from)) {
            WithDocument(open, [this, &file]() { return OpenFile(file); });
        }
    };
    host.updateParts = [this]() { UpdatePartsOfAll(); };
    host.moved = [this](const QString& from, const QString& to) { MoveOpenFile(from, to); };
    host.viewName = [this]() {
        return documentPath_.isEmpty() ? tr("New model") : QFileInfo(documentPath_).completeBaseName();
    };
    host.makeView = [this](QString& problem) { return ViewToShare(problem); };
    pdmPage_ = new PdmPage(std::move(host), viewportHost_);
    FollowCompanyRules(*pdmPage_);
    connect(pdmPage_, &PdmPage::StateChanged, this, &DesktopWorkspace::UpdatePdmButtons);
    connect(pdmPage_, &PdmPage::Message, this, &DesktopWorkspace::StatusMessage);
    connect(pdmPage_, &PdmPage::Refused, this, &DesktopWorkspace::Refuse);
    UpdatePdmButtons();
}

void DesktopWorkspace::ShowPdm(bool show) {
    if (show == pdmShown_) {
        return;
    }
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
    }
    if (!pdmPage_) {
        MakePdmPage();
    }
    pdmShown_ = show;
    tiles_->ShowDocumentWindows();
    for (auto* action : modelShortcuts_) {
        action->setEnabled(!show && !inSketch_);
    }
    browserDock_->setVisible(!show && !atHome_);
    ShowPanelColumn();
    navBar_->setVisible(!show);
    miniToolbar_->hide();
    pdmPage_->setVisible(show);
    if (show) {
        pdmPage_->ReloadSoon();
        pdmPage_->setFocus();
    } else {
        viewportHost_->setFocus();
    }
    viewCube_->ShowViewCube(); // Also puts the page in its place
}

std::vector<QString> DesktopWorkspace::FilesItUses() const {
    std::vector<QString> files;
    const auto add = [&files](const std::string& file) {
        if (!file.empty() && !generators::IsLibraryKey(file)) {
            files.push_back(PresentFile(QString::fromStdString(file)));
        }
    };
    if (presentation_) {
        add(presentation_->model.toStdString()); // The parts belong to the model
        return files;
    }
    if (drawingFile_) {
        add(drawingFile_->latest.toStdString());
        for (const auto& source : drawing_.Get().sources) {
            add(source.file);
        }
        return files;
    }
    for (const auto& feature : session_.ExportState().features) {
        add(feature.componentFile);
    }
    add(sheetPath_.toStdString());
    return files;
}

std::optional<bool> DesktopWorkspace::SaveNewIntoVault() {
    if (!pdmPage_) {
        if (!PdmPage::KnowsVault()) {
            return std::nullopt;
        }
        MakePdmPage(); // The Spark Vault tab was not opened yet.
    }
    const auto place = pdmPage_->PlaceForNew();
    if (place == PdmPage::NewFile::NoVault || place == PdmPage::NewFile::MayNotAdd) {
        return std::nullopt;
    }
    QMessageBox box(QMessageBox::Question, tr("Save"), tr("Where do you want to save %1?").arg(documentName_), QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("pdmSaveWhere"));
    if (place == PdmPage::NewFile::NotConnected) {
        box.setInformativeText(tr("The vault keeps every version of it. It is not connected yet, so Spark Designer connects first."));
    } else if (place == PdmPage::NewFile::UsesOthers) {
        box.setInformativeText(tr("The vault %1 keeps every version of it. It uses files that are not in the vault yet. For the vault, "
                                  "choose a folder for it first. Spark Designer then puts it into the vault together with those files.")
                                   .arg(pdmPage_->VaultName()));
    } else {
        box.setInformativeText(tr("The vault %1 keeps every version of it.").arg(pdmPage_->VaultName()));
    }
    auto* vault = box.addButton(tr("In the Vault"), QMessageBox::AcceptRole);
    vault->setObjectName(QStringLiteral("pdmSaveInVault"));
    auto* elsewhere = box.addButton(tr("In a Folder"), QMessageBox::ActionRole);
    elsewhere->setObjectName(QStringLiteral("pdmSaveInFolder"));
    box.setDefaultButton(vault);
    box.exec();
    if (box.clickedButton() == elsewhere) {
        return std::nullopt;
    }
    if (box.clickedButton() != vault) {
        return false;
    }
    if (place == PdmPage::NewFile::NotConnected) {
        // Connecting goes on in the background. Until then nothing is saved, so a window that wants to close stays open.
        pdmPage_->ConnectFor([this, document = shown_]() {
            if (document != shown_) {
                return;
            }
            if (pdmPage_->PlaceForNew() == PdmPage::NewFile::Ready) {
                pdmPage_->SaveNew(this);
            } else if (!SaveNewIntoVault()) {
                OnSaveAs();
            }
        });
        return false;
    }
    if (place == PdmPage::NewFile::UsesOthers) {
        if (OnSaveAs()) {
            pdmPage_->Do(PdmCommand::AddDocument);
        }
        return false; // Adding goes on in the background, and needs this document.
    }
    return pdmPage_->SaveNew(this);
}

bool DesktopWorkspace::MayWriteTo(const QString& file) {
    const auto tracked = Workspace::Find(ToPath(FileWith(file)));
    if (!tracked || tracked->checkedOut) {
        return true;
    }
    const bool connected = pdmPage_ && pdmPage_->IsConnected() && QFileInfo(pdmPage_->Root()) == QFileInfo(QString::fromStdU16String(tracked->root.u16string()));
    QMessageBox box(QMessageBox::Warning, tr("Save"), tr("%1 belongs to the vault %2 and is not checked out on this device.")
                                                          .arg(QFileInfo(file).fileName(), QString::fromStdString(tracked->vault)),
                    QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("pdmSaveGuard"));
    box.setInformativeText(connected ? tr("Check it out to save your changes, or save them under another name.")
                                     : tr("Connect to the vault in the Spark Vault tab and check it out, or save your changes under another name."));
    auto* checkOut = connected ? box.addButton(tr("Check Out and Save"), QMessageBox::AcceptRole) : nullptr;
    if (checkOut) {
        checkOut->setObjectName(QStringLiteral("pdmCheckOutAndSave"));
        box.setDefaultButton(checkOut);
    }
    box.exec();
    if (!checkOut || box.clickedButton() != checkOut) {
        return false;
    }
    if (const auto reason = pdmPage_->CheckOutForSave(tracked->file)) {
        QMessageBox::critical(this, tr("Save"), tr("%1 was not saved. %2").arg(QFileInfo(file).fileName(), *reason));
        return false;
    }
    return true;
}

} // namespace spark3d::ui::desktop
