#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "model_files.hpp"
#include "parameter_dialog.hpp"
#include "pdm_page.hpp"
#include "ribbon_builder.hpp"

#include <QDesktopServices>
#include <QDockWidget>
#include <QFileInfo>
#include <QFrame>
#include <QMessageBox>
#include <QPushButton>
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
    auto* connectButton = large("pdmConnectButton", tr("Connect"), "pdm-connect", C::Connect, tr("Opens a vault on this computer or on a server"));
    auto* server = MakeSmallButtons(this, {item("pdmUsersButton", tr("Users"), "pdm-users", C::Users, tr("Sets who may use the vault, and what they may do")),
                                           item("pdmServerInfoButton", tr("Server Info"), "pdm-server-info", C::ServerInfo,
                                                tr("Shows the server, and backs up or stops the one on this computer"))});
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
    auto* open = large("pdmOpenButton", tr("Open"), "pdm-open", C::Open, tr("Opens the file in the 3D view"));
    auto* place = large("pdmPlaceButton", tr("Place in\nAssembly"), "pdm-place", C::Place, tr("Places the part into the open assembly"));
    auto* release = large("pdmReleaseButton", tr("Release"), "pdm-release", C::Release, tr("Approves files for production and locks them"));
    auto* revision = large("pdmNewRevisionButton", tr("New\nRevision"), "pdm-new-revision", C::NewRevision,
                           tr("Opens released files for changes under the next letter"));
    auto* states = MakeSmallButtons(this, {item("pdmToReviewButton", tr("Send to Review"), "pdm-to-review", C::ToReview, tr("Asks for files to be checked and released")),
                                           item("pdmToWorkButton", tr("Back to Work"), "pdm-to-work", C::ToInWork, tr("Lets files be changed again")),
                                           item("pdmObsoleteButton", tr("Make Obsolete"), "pdm-obsolete", C::Obsolete, tr("Marks files that should no longer be used"))});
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
                                        {tr("Work"), {checkOut, checkIn, work}, true},
                                        {tr("Use"), {open, place}},
                                        {tr("Release"), {release, revision, states}},
                                        {tr("Share"), {share, views}},
                                        {tr("Manage"), {names, removal}}});
    pdmTabIndex_ = ribbon_->addTab(tab, tr("PDM"));
    for (const auto& [name, command] : commands) {
        pdmButtons_.emplace_back(tab->findChild<QToolButton*>(name), static_cast<int>(command));
    }
    UpdatePdmButtons();
}

void DesktopWorkspace::UpdatePdmButtons() {
    for (const auto& [button, command] : pdmButtons_) {
        const auto wanted = static_cast<PdmCommand>(command);
        button->setEnabled(pdmPage_ ? pdmPage_->Can(wanted) : wanted == PdmCommand::Connect);
    }
}

void DesktopWorkspace::RunPdm(int command) {
    ribbon_->setCurrentIndex(pdmTabIndex_);
    ShowPdm(true);
    ClearError();
    pdmPage_->Do(static_cast<PdmCommand>(command));
}

void DesktopWorkspace::MakePdmPage() {
    PdmHost host;
    host.documentFile = [this]() { return documentPath_; };
    host.isModified = [this]() { return IsModified(); };
    host.save = [this]() { return OnSave(); };
    host.open = [this](const QString& file) {
        const QString pattern = QStringLiteral("*.") + QFileInfo(file).suffix().toLower();
        if (!OpenFilter(true).contains(pattern)) {
            // Never starts a file that someone else put into the vault. It could be a program.
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
            emit StatusMessage(tr("SPARK3D cannot open %1. This is its folder.").arg(QFileInfo(file).fileName()));
            return;
        }
        OpenInTab(file);
    };
    host.place = [this](const QString& file) {
        LeaveDrawing();
        placeAgain_ = {document::ComponentFileName(ToPath(file)), {}};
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
    browserDock_->setVisible(!show);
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

bool DesktopWorkspace::MayWriteTo(const QString& file) {
    const auto tracked = Workspace::Find(ToPath(file));
    if (!tracked || tracked->checkedOut) {
        return true;
    }
    const bool connected = pdmPage_ && pdmPage_->IsConnected() && QFileInfo(pdmPage_->Root()) == QFileInfo(QString::fromStdU16String(tracked->root.u16string()));
    QMessageBox box(QMessageBox::Warning, tr("Save"), tr("%1 belongs to the vault %2 and is not checked out.")
                                                          .arg(QFileInfo(file).fileName(), QString::fromStdString(tracked->vault)),
                    QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("pdmSaveGuard"));
    box.setInformativeText(connected ? tr("Check it out to save your changes, or save them under another name.")
                                     : tr("Connect to the vault in the PDM tab and check it out, or save your changes under another name."));
    auto* checkOut = connected ? box.addButton(tr("Check Out and Save"), QMessageBox::AcceptRole) : nullptr;
    if (checkOut) {
        checkOut->setObjectName(QStringLiteral("pdmCheckOutAndSave"));
        box.setDefaultButton(checkOut);
    }
    box.exec();
    return checkOut && box.clickedButton() == checkOut && pdmPage_->CheckOutForSave(tracked->file);
}

} // namespace spark3d::ui::desktop
