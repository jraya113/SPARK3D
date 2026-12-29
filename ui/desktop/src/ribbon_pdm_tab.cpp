#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "drawing_file_models.hpp"
#include "file_path.hpp"
#include "model_files.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "pdm_page.hpp"
#include "pdm_touch_window.hpp"
#include "ribbon_builder.hpp"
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
    using C = PdmCommand;
    std::vector<std::pair<QString, C>> commands;
    const auto item = [&](const char* name, const QString& text, const char* icon, C command, const QString& tip) {
        commands.emplace_back(QString::fromLatin1(name), command);
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon), [this, command]() { RunPdm(static_cast<int>(command)); }, tip};
    };
    const auto large = [&](const char* name, const QString& text, const char* icon, C command, const QString& tip) {
        return MakeLargeButton(this, item(name, text, icon, command, tip));
    };
    auto* connectButton = large("pdmConnectButton", tr("Connect"), "pdm-connect", C::Connect, tr("Opens a vault in Google Drive, on this computer or on a server"));
    auto* server = MakeSmallButtons(this, {item("pdmUsersButton", tr("Users"), "pdm-users", C::Users, tr("Sets who may use the vault, and what they may do")),
                                           item("pdmServerInfoButton", tr("Server Info"), "pdm-server-info", C::ServerInfo,
                                                tr("Shows the server, and backs up or stops the one on this computer")),
                                           item("pdmStorageButton", tr("Storage"), "pdm-storage", C::Storage,
                                                tr("Checks the files in the vault for damage, repairs them and deletes unused ones"))});
    auto* document = large("pdmAddDocumentButton", tr("Add This\nDocument"), "pdm-add-document", C::AddDocument,
                           tr("Puts the open document and its parts into the vault"));
    auto* add = MakeSmallButtons(this, {item("pdmAddFilesButton", tr("Add Files"), "pdm-add-files", C::AddFiles, tr("Puts files from this computer into the vault")),
                                        item("pdmNewFolderButton", tr("New Folder"), "pdm-new-folder", C::NewFolder, tr("Makes a folder in the vault"))});
    auto* checkOut = large("pdmCheckOutButton", tr("Check\nOut"), "pdm-check-out", C::CheckOut, tr("Reserves files for you, so that you can change them"));
    auto* checkIn = large("pdmCheckInButton", tr("Check\nIn"), "pdm-check-in", C::CheckIn, tr("Stores your changes as a new version"));
    auto* work = MakeSmallButtons(this, {item("pdmUndoCheckOutButton", tr("Undo Check-Out"), "pdm-undo-check-out", C::UndoCheckOut,
                                              tr("Gives files back without a new version")),
                                         item("pdmGetLatestButton", tr("Get Latest"), "pdm-get-latest", C::GetLatest,
                                              tr("Brings the newest version and all its parts to this computer")),
                                         item("pdmGetVersionButton", tr("Get Version"), "pdm-get-version", C::GetVersion,
                                              tr("Brings an older version to this computer, with its parts as they were"))});
    auto* branches = large("pdmBranchesButton", tr("Branches"), "pdm-branches", C::Branches,
                           tr("Tries out a change beside the main version, and then takes it over or drops it"));
    auto* open = large("pdmOpenButton", tr("Open"), "pdm-open", C::Open, tr("Opens the file in the 3D view"));
    auto* place = large("pdmPlaceButton", tr("Place in\nAssembly"), "pdm-place", C::Place, tr("Places the part into the open assembly"));
    auto* release = large("pdmReleaseButton", tr("Release"), "pdm-release", C::Release, tr("Approves files for production and locks them"));
    auto* revision = large("pdmNewRevisionButton", tr("New\nRevision"), "pdm-new-revision", C::NewRevision,
                           tr("Opens released files for changes under the next letter"));
    auto* orders = large("pdmOrdersButton", tr("Change\nOrders"), "pdm-orders", C::Orders,
                         tr("Reviews, approves and releases several files as one change, and shows which assemblies it affects"));
    auto* states = MakeSmallButtons(this, {item("pdmToReviewButton", tr("Send to Review"), "pdm-to-review", C::ToReview, tr("Asks for files to be checked and released")),
                                           item("pdmToWorkButton", tr("Back to Work"), "pdm-to-work", C::ToInWork, tr("Lets files be changed again")),
                                           item("pdmObsoleteButton", tr("Make Obsolete"), "pdm-obsolete", C::Obsolete, tr("Marks files that should no longer be used"))});
    auto* structure = MakeSmallButtons(this, {item("pdmPartsListButton", tr("Parts List"), "pdm-parts-list", C::PartsList,
                                                   tr("Lists all parts of an assembly at all levels, with how many it needs")),
                                              item("pdmWhereUsedButton", tr("Where Used"), "pdm-where-used", C::WhereUsed,
                                                   tr("Lists every assembly that a file ends up in, at all levels")),
                                              item("pdmPartVersionsButton", tr("Part Versions"), "pdm-part-versions", C::PartVersions,
                                                   tr("Sets which version of each part an assembly takes"))});
    auto* names = MakeSmallButtons(this, {item("pdmRenameButton", tr("Rename"), "pdm-rename", C::Rename, tr("Renames a file or folder of the vault")),
                                          item("pdmMoveButton", tr("Move"), "pdm-move", C::Move, tr("Moves a file to another folder of the vault")),
                                          item("pdmRefreshButton", tr("Refresh"), "pdm-refresh", C::Refresh, tr("Reads the vault again"))});
    auto* removal = MakeSmallButtons(this, {item("pdmDeleteButton", tr("Delete"), "pdm-delete", C::Delete, tr("Deletes files or an empty folder from the vault")),
                                            item("pdmRestoreButton", tr("Restore"), "pdm-restore", C::Restore, tr("Brings a deleted file back")),
                                            item("pdmRollBackButton", tr("Roll Back"), "pdm-roll-back", C::RollBack,
                                                 tr("Makes an older version the newest one again"))});
    auto* share = large("pdmShareViewButton", tr("Share\nView"), "pdm-share-view", C::ShareView,
                        tr("Makes a link that shows the open model in a web browser, where others can write comments"));
    auto* views = large("pdmSharedViewsButton", tr("Shared\nViews"), "pdm-shared-views", C::SharedViews,
                        tr("Lists the shared views with their links and comments, and ends sharing"));
    auto* tab = MakeRibbonTab(ribbon_, {{tr("Vault"), {connectButton, server}, true},
                                        {tr("Add"), {document, add}},
                                        {tr("Work"), {checkOut, checkIn, work, branches}, true},
                                        {tr("Use"), {open, place, structure}},
                                        {tr("Release"), {release, revision, states, orders}},
                                        {tr("Share"), {share, views}},
                                        {tr("Manage"), {names, removal}}});
    pdmTabIndex_ = ribbon_->addTab(tab, tr("Spark Vault"));
    for (const auto& [name, command] : commands) {
        pdmButtons_.emplace_back(tab->findChild<QToolButton*>(name), static_cast<int>(command));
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
    host.withEnding = [this](const QString& name) { return WithEndingOfNew(name); };
    host.saveAs = [this](const QString& file) { return OnFinishSketch() && SaveTo(file); };
    host.usedFiles = [this]() { return FilesItUses(); };
    host.open = [this](const QString& file) {
        const QString pattern = QStringLiteral("*.") + QFileInfo(file).suffix().toLower();
        if (!OpenFilter(true).contains(pattern, Qt::CaseInsensitive)) {
            // Never starts a file that someone else put into the vault. It could be a program.
#ifdef Q_OS_ANDROID
            emit pdmPage_->Refused(tr("SPARK3D cannot open %1.").arg(QFileInfo(file).fileName()));
            return;
#endif
            QDesktopServices::openUrl(QUrl::fromLocalFile(FolderWith(file)));
            emit StatusMessage(tr("SPARK3D cannot open %1. This is its folder.").arg(QFileInfo(file).fileName()));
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
    ShowDocumentWindows();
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
    ShowViewCube(); // Also puts the page in its place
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
        box.setInformativeText(tr("The vault keeps every version of it. It is not connected yet, so SPARK3D connects first."));
    } else if (place == PdmPage::NewFile::UsesOthers) {
        box.setInformativeText(tr("The vault %1 keeps every version of it. It uses files that are not in the vault yet. For the vault, "
                                  "choose a folder for it first. SPARK3D then puts it into the vault together with those files.")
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
