// The commands of the page of Spark Vault.
#include "pdm_page.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "pdm_branches.hpp"
#include "pdm_dialogs.hpp"
#include "pdm_finder.hpp"
#include "pdm_items.hpp"
#include "pdm_mail.hpp"
#include "pdm_manufacturing.hpp"
#include "pdm_model_compare.hpp"
#include "pdm_orders.hpp"
#include "pdm_page_parts.hpp"
#include "pdm_production.hpp"
#include "pdm_release_files.hpp"
#include "pdm_rules.hpp"
#include "pdm_storage.hpp"
#include "pdm_structure.hpp"
#include "pdm_views.hpp"
#include "settings.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QCryptographicHash>
#include <QInputDialog>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using namespace services::pdm;

// ---------------------------------------------------------------------------------------------
// Commands

bool PdmPage::Can(PdmCommand command) const {
    if (!session_.Busy().isEmpty()) {
        return false;
    }
    if (command == PdmCommand::Connect) {
        return true;
    }
    if (!connected_) {
        return false;
    }
    const auto selected = Selected();
    const bool any = !selected.empty();
    const bool one = selected.size() == 1;
    const bool deleted = view_ == View::Deleted;
    const auto all = [&](const auto& test) { return any && !deleted && std::ranges::all_of(selected, test); };
    const auto isMine = [this](const Row* row) { return row->file.checkedOutBy == me_.name; };
    const auto inState = [&](State state) { return all([state](const Row* row) { return row->file.state == state && row->file.checkedOutBy.empty(); }); };
    const auto mayMove = [&, role = RoleHere()](State to) {
        return all([&](const Row* row) { return row->file.checkedOutBy.empty() && Vault::MayMove(row->file.state, to, role); });
    };
    switch (command) {
    case PdmCommand::Connect:
    case PdmCommand::ServerInfo:
    case PdmCommand::Orders:
    case PdmCommand::Branches:
    case PdmCommand::Find:
    case PdmCommand::Waiting:
    case PdmCommand::Items:
    case PdmCommand::Refresh: return true;
    case PdmCommand::Users: return me_.role == Role::Administrator && !vault_.isCloud;
    case PdmCommand::FolderRights: return me_.role == Role::Administrator && !vault_.isCloud && view_ == View::Folder && folder_ != 0;
    case PdmCommand::Archive: return view_ == View::Folder && folders_.MayArchive(folder_);
    case PdmCommand::OwnState: return MayEdit() && all([](const Row* row) { return row->file.checkedOutBy.empty(); });
    case PdmCommand::VaultSettings:
    case PdmCommand::Storage: return me_.role == Role::Administrator;
    case PdmCommand::ProductionFiles: return one && !deleted && services::pdm::KindOf(selected.front()->file) != package::OwnFile::None;
    case PdmCommand::AddFiles:
    case PdmCommand::NewFolder: return MayEdit() && view_ == View::Folder;
    case PdmCommand::AddDocument: return MayEdit() && view_ == View::Folder;
    case PdmCommand::GetLatest: return any && !deleted;
    case PdmCommand::GetVersion: return one && !deleted;
    case PdmCommand::CheckOut: return MayEdit() && inState(State::InWork);
    case PdmCommand::CheckIn: return MayEdit() && all(isMine);
    case PdmCommand::UndoCheckOut:
        return MayEdit() && all([&](const Row* row) { return isMine(row) || (me_.role == Role::Administrator && !row->file.checkedOutBy.empty()); });
    case PdmCommand::Open: return one && !deleted;
    case PdmCommand::Place: return one && !deleted && package::IsModel(services::pdm::KindOf(selected.front()->file));
    case PdmCommand::ToInWork: return mayMove(State::InWork);
    case PdmCommand::ToReview: return mayMove(State::InReview);
    case PdmCommand::Release: return mayMove(State::Released);
    case PdmCommand::Obsolete: return mayMove(State::Obsolete);
    case PdmCommand::NewRevision: return MayEdit() && inState(State::Released);
    case PdmCommand::Rename: return MayEdit() && (one || (!any && folder_ != 0)) && !deleted;
    case PdmCommand::Move: return MayEdit() && one && !deleted;
    case PdmCommand::CopyDesign:
    case PdmCommand::EditProperties: return MayEdit() && any && !deleted;
#ifdef SPARK3D_HAS_SHAPE_FILES
    case PdmCommand::SameShape: return selected.size() <= 1 && !deleted;
#else
    case PdmCommand::SameShape: return false;
#endif
    case PdmCommand::Delete: return MayEdit() && (any || folder_ != 0) && !deleted;
    case PdmCommand::Restore: return MayEdit() && one && deleted;
    case PdmCommand::ShareView: return MayEdit() && !vault_.isCloud;
    case PdmCommand::Mail:
    case PdmCommand::SharedViews: return !vault_.isCloud;
    case PdmCommand::RollBack: return MayEdit() && one && !deleted && inState(State::InWork);
    case PdmCommand::ManufacturingList:
    case PdmCommand::PartsList: return one && !deleted && selected.front()->file.usesModels;
    case PdmCommand::WhatChanged: return one && !deleted && PdmModelCompareDialog::Takes(selected.front()->file);
    case PdmCommand::Comments:
    case PdmCommand::WhereUsed: return one && !deleted;
    case PdmCommand::PartVersions:
        return MayEdit() && one && !deleted && selected.front()->file.usesModels && (inState(State::InWork) || isMine(selected.front()));
    }
    return false;
}

void PdmPage::ShowUsers() {
    PdmUsersDialog dialog(session_, this);
    dialog.exec();
    Reload();
}

void PdmPage::AskForFiles() {
    std::vector<std::filesystem::path> files;
    for (const auto& file : files::OpenFileNames(this, tr("Add Files to the Vault"))) {
        files.push_back(ToPath(file));
    }
    if (!files.empty()) {
        AddFiles(files, {});
    }
}

void PdmPage::AddOpenDocument() {
    if (host_.documentFile().isEmpty() && PlaceForNew() == NewFile::Ready) {
        SaveNew(this);
        return;
    }
    if ((host_.documentFile().isEmpty() || host_.isModified()) && !host_.save()) {
        return;
    }
    const QString file = host_.documentFile();
    if (!file.isEmpty()) {
        AddFiles({ToPath(file)}, file);
    }
}

void PdmPage::AddNewFolder() {
    const QString name = QInputDialog::getText(this, tr("New Folder"), tr("Name of the folder")).trimmed();
    if (!name.isEmpty()) {
        Send(
            tr("Making the folder"),
            [parent = folder_, text = name.toStdString()](PdmSession::Access& access) { access.client->AddFolder(parent, text); },
            tr("Made the folder %1.").arg(name));
    }
}

void PdmPage::GiveBack(int count, const std::vector<Id>& ids) {
    if (QMessageBox::question(this, tr("Undo Check-Out"),
                              tr("Give back %1? Changes since the check-out are lost.").arg(CountText(count))) == QMessageBox::Yes) {
        Fetch(
            tr("Undoing the check-out"), [ids](Workspace& files) { return files.UndoCheckOut(ids); },
            tr("Gave back %1.").arg(CountText(count)), {}, true);
    }
}

void PdmPage::StartRevision(const std::vector<Id>& ids, int count) {
    if (const auto comment = AskComment(tr("New Revision"), tr("What is the new revision for?"))) {
        Send(
            tr("Starting the revision"),
            [ids, text = comment->toStdString()](PdmSession::Access& access) { access.client->Revise(ids, text); },
            tr("Started a new revision of %1. Check out what you want to change.").arg(CountText(count)));
    }
}

void PdmPage::FindFiles() {
    if (finder_->Ask(this)) {
        ShowFound();
    } else {
        Reload(); // The saved searches can be others now.
    }
}

void PdmPage::FindSameShape(int count) {
    if (finder_->AskSameShape(count == 0 ? std::nullopt : std::optional(Selected().front()->file), this)) {
        ShowFound();
    }
}

void PdmPage::RestoreFile(const std::vector<Id>& ids) {
    Send(
        tr("Restoring"), [id = ids.front()](PdmSession::Access& access) { access.client->RestoreFile(id); },
        tr("Restored %1.").arg(Q(Selected().front()->file.path)));
}

void PdmPage::ShowStructure(PdmCommand command) {
    using Kind = PdmStructureDialog::Kind;
    PdmStructureDialog dialog(session_, Selected().front()->file, command == PdmCommand::PartsList ? Kind::Parts : Kind::WhereUsed, MayEdit(), this);
    dialog.exec();
}

void PdmPage::ShowBranchesOrOrders(PdmCommand command) {
    std::vector<FileInfo> files;
    if (view_ != View::Deleted) {
        for (const Row* row : Selected()) {
            files.push_back(row->file);
        }
    }
    if (command == PdmCommand::Branches) {
        PdmBranchesDialog dialog(session_, MayEditSome(), std::move(files), this);
        dialog.exec();
        if (dialog.FolderToShow() != 0) {
            GoTo(dialog.FolderToShow());
        } else {
            Reload();
        }
        return;
    }
    PdmOrdersDialog dialog(session_, folders_.HighestRole(), std::move(files), this);
    dialog.exec();
    Reload();
    releases_->Look(vault_.id);
}

void PdmPage::ShowProductionFiles() {
    PdmProductionDialog dialog(session_, *releases_, Selected().front()->file, RoleHere() >= Role::Approver, this);
    dialog.exec();
}

void PdmPage::ShowStorage() {
    PdmStorageDialog dialog(session_, vault_.isCloud, this);
    dialog.exec();
    Reload();
}

void PdmPage::Do(PdmCommand command) {
    if (!Can(command)) {
        return;
    }
    const auto ids = SelectedIds();
    const auto count = static_cast<int>(ids.size());
    switch (command) {
    case PdmCommand::Connect:
        whenConnected_ = nullptr;
        Connect();
        break;
    case PdmCommand::Users: ShowUsers(); break;
    case PdmCommand::ServerInfo: ShowServerInfo(); break;
    case PdmCommand::AddFiles: AskForFiles(); break;
    case PdmCommand::AddDocument: AddOpenDocument(); break;
    case PdmCommand::NewFolder: AddNewFolder(); break;
    case PdmCommand::GetLatest:
        Fetch(tr("Getting files"), [ids](Workspace& files) { return files.Get(ids); }, tr("Got %1, with all parts.").arg(CountText(count)));
        break;
    case PdmCommand::GetVersion: PickVersion(false); break;
    case PdmCommand::CheckOut:
        Fetch(tr("Checking out"), [ids](Workspace& files) { return files.CheckOut(ids); }, tr("Checked out %1.").arg(CountText(count)));
        break;
    case PdmCommand::CheckIn: CheckIn(); break;
    case PdmCommand::UndoCheckOut: GiveBack(count, ids); break;
    case PdmCommand::Open: UseSelected(host_.open); break;
    case PdmCommand::Place: UseSelected(host_.place); break;
    case PdmCommand::ToInWork: ChangeState(State::InWork); break;
    case PdmCommand::ToReview: ChangeState(State::InReview); break;
    case PdmCommand::Release: ChangeState(State::Released); break;
    case PdmCommand::Obsolete: ChangeState(State::Obsolete); break;
    case PdmCommand::NewRevision: StartRevision(ids, count); break;
    case PdmCommand::Refresh:
        Reload();
        releases_->Look(vault_.id);
        break;
    case PdmCommand::Rename: Rename(); break;
    case PdmCommand::Move: Move(); break;
    case PdmCommand::CopyDesign: CopyDesign(); break;
    case PdmCommand::EditProperties: EditProperties(); break;
    case PdmCommand::Comments: ShowComments(Selected().front()->file); break;
    case PdmCommand::Waiting: ShowTasks(); break;
    case PdmCommand::WhatChanged: PdmModelCompareDialog(session_, Selected().front()->file, this).exec(); break;
    case PdmCommand::Items: PdmItemsDialog(session_, MayEditSome(), this).exec(); break;
    case PdmCommand::ManufacturingList: PdmManufacturingDialog(session_, Selected().front()->file, MayEditSome(), this).exec(); break;
    case PdmCommand::Find: FindFiles(); break;
    case PdmCommand::SameShape: FindSameShape(count); break;
    case PdmCommand::Delete: Delete(); break;
    case PdmCommand::Restore: RestoreFile(ids); break;
    case PdmCommand::RollBack: PickVersion(true); break;
    case PdmCommand::ShareView: ShareView(); break;
    case PdmCommand::SharedViews: ShowViews(0); break;
    case PdmCommand::PartsList:
    case PdmCommand::WhereUsed: ShowStructure(command); break;
    case PdmCommand::PartVersions: SetPartVersions(); break;
    case PdmCommand::Branches:
    case PdmCommand::Orders: ShowBranchesOrOrders(command); break;
    case PdmCommand::ProductionFiles: ShowProductionFiles(); break;
    case PdmCommand::VaultSettings: ShowSettings(); break;
    case PdmCommand::Mail: PdmMailDialog(session_, me_.role == Role::Administrator, this).exec(); break;
    case PdmCommand::FolderRights:
        PdmFolderRightsDialog(session_, folder_, folders_.Path(folder_), this).exec();
        Reload();
        break;
    case PdmCommand::Archive: ArchiveFolder(); break;
    case PdmCommand::OwnState: SetOwnState(); break;
    case PdmCommand::Storage: ShowStorage(); break;
    }
}

void PdmPage::UseSelected(std::function<void(const QString& file)> use) {
    if (!Can(PdmCommand::Open)) {
        return;
    }
    const auto& file = Selected().front()->file;
    // Its parts can be missing although the file itself is here.
    Fetch(tr("Getting %1").arg(Q(file.name)), [ids = SelectedIds()](Workspace& files) { return files.Get(ids); }, {},
          [local = HerePath(file.path), use = std::move(use)]() { use(local); });
}

void PdmPage::OpenFromVault(Id file, const QString& path) {
    Fetch(tr("Getting %1").arg(path), [file](Workspace& files) { return files.Get({file}); }, {},
          [this, path]() { host_.open(root_ + QLatin1Char('/') + path); });
}

void PdmPage::Ask(std::function<std::string(PdmSession::Access&)> work, std::function<void(const std::string&)> done, std::function<void(const QString&)> failed) {
    session_.Run<std::string>({}, std::move(work), std::move(done), [failed = std::move(failed)](const Problem& problem) { failed(QString::fromUtf8(problem.what())); });
}

void PdmPage::DescribeShapes(const std::vector<std::string>& endings, std::function<std::string(const std::filesystem::path&)> describe,
                             std::function<bool(const std::string&)> isKnown, std::function<void(const std::vector<ShapeInfo>&)> done,
                             std::function<void(const QString&)> failed) {
    session_.Run<std::vector<ShapeInfo>>(
        tr("Looking at the shapes in the vault"),
        [this, endings, describe = std::move(describe), isKnown = std::move(isKnown), mayStore = MayEditSome()](PdmSession::Access& access) {
            auto shapes = access.client->Shapes(endings);
            std::map<std::string, std::string> fresh; // By contents, because copies of a file have the same
            std::map<std::string, std::string> unsaved;
            const auto save = [&]() {
                if (mayStore && !unsaved.empty()) {
                    access.client->StoreShapes(unsaved);
                }
                unsaved.clear();
            };
            const QTemporaryDir folder;
            if (!folder.isValid()) {
                throw VaultError("There is no place for temporary files. " + folder.errorString().toStdString());
            }
            for (std::size_t i = 0; i < shapes.size(); ++i) {
                auto& shape = shapes[i];
                emit ShapeProgress(static_cast<int>(i), static_cast<int>(shapes.size()));
                if (isKnown(shape.shape)) {
                    continue;
                }
                auto known = fresh.find(shape.content);
                if (known == fresh.end()) {
                    const auto name = std::filesystem::path(std::u8string(shape.path.begin(), shape.path.end())).extension();
                    auto copy = ToPath(folder.path()) / ("shape" + std::to_string(i));
                    copy += name;
                    access.client->Download(shape.content, copy);
                    known = fresh.emplace(shape.content, describe(copy)).first;
                    unsaved.insert(*known);
                    std::error_code left;
                    std::filesystem::remove(copy, left);
                    if (unsaved.size() >= 20) {
                        save(); // Stopping the search does not lose these.
                    }
                }
                shape.shape = known->second;
            }
            save();
            return shapes;
        },
        std::move(done), [failed = std::move(failed)](const Problem& problem) { failed(QString::fromUtf8(problem.what())); });
}

void PdmPage::SetPartVersions() {
    session_.Run<FileDetails>(
        tr("Reading the parts"), [id = SelectedIds().front()](PdmSession::Access& access) { return access.client->Details(id); },
        [this](const FileDetails& assembly) {
            PdmPartVersionsDialog dialog(assembly, this);
            if (dialog.exec() != QDialog::Accepted || dialog.Changes().empty()) {
                return;
            }
            Send(tr("Setting the versions"),
                 [id = assembly.file.id, changes = dialog.Changes()](PdmSession::Access& access) {
                     for (const auto& change : changes) {
                         access.client->SetFollow(id, {change.part}, change.follow, change.version);
                     }
                 },
                 tr("Set the versions of the parts of %1. Get Latest brings them to this computer.").arg(Q(assembly.file.name)));
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::ShareView() {
    QString problem;
    const QByteArray view = host_.makeView(problem);
    if (view.isEmpty()) {
        emit Refused(problem);
        return;
    }
    PdmShareDialog dialog(host_.viewName(), login_.local && !login_.local->network, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    session_.Run<SharedView>(
        tr("Sharing the view"),
        [view, name = dialog.Name().toStdString(), days = dialog.Days()](PdmSession::Access& access) {
            QTemporaryFile file;
            if (!file.open() || file.write(view) != view.size() || !file.flush()) {
                throw VaultError("The view cannot be written. " + file.errorString().toStdString());
            }
            const std::string content = QCryptographicHash::hash(view, QCryptographicHash::Sha256).toHex().toStdString();
            access.client->Upload(ToPath(file.fileName()), content);
            return access.client->ShareView(name, content, days);
        },
        [this](const SharedView& shared) {
            Tell(tr("Shared the view %1. Copy its link and send it to others.").arg(Q(shared.name)));
            ShowViews(shared.id);
        },
        [this](const Problem& failed) { Fail(failed); });
}

void PdmPage::ShowViews(Id select) {
    PdmViewsDialog dialog(session_, login_, select, this);
    dialog.exec();
}

void PdmPage::ShowSettings() {
    using Read = std::pair<VaultSettings, std::vector<UserInfo>>;
    session_.Run<Read>(
        tr("Reading the settings"),
        [hasServer = !login_.drive](PdmSession::Access& access) {
            return Read{access.client->Settings(), hasServer ? access.client->Users() : std::vector<UserInfo>{{access.client->Me().name, Role::Administrator, true}}};
        },
        [this](const Read& read) {
            PdmVaultChoices choices{folders_.Choices(), {}, !login_.drive};
            for (const auto& user : read.second) {
                if (user.active && user.role >= Role::Approver) {
                    choices.makers << Q(user.name);
                }
            }
            PdmVaultSettingsDialog dialog(read.first, std::move(choices), this);
            if (dialog.exec() == QDialog::Accepted) {
                Send(tr("Saving the settings"), [wanted = dialog.Settings()](PdmSession::Access& access) { access.client->ChangeSettings(wanted); },
                     tr("Saved the settings of the vault."));
            }
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::TakeNumbers(PdmSession::Access& access) {
    const auto numbered = access.files->TakeNumbered();
    if (!numbered.empty()) {
        QMetaObject::invokeMethod(this, [this, numbered]() {
            const auto modified = OpenChanges();
            // Even with a number of its own, an assembly on show holds parts that just got theirs.
            const QString shown = host_.documentFile();
            const bool usesParts = !shown.isEmpty() && package::OwnFileAt(ToPath(shown)) == package::OwnFile::Assembly && Workspace::Find(ToPath(shown));
            for (const auto& open : host_.openFiles(false)) {
                if (((usesParts && open == shown) || std::ranges::any_of(numbered, [&](const auto& file) { return IsCopyOf(open, file); })) &&
                    !modified.contains(std::filesystem::weakly_canonical(ToPath(open)))) {
                    host_.reload(open, open);
                }
            }
        }, Qt::QueuedConnection);
    }
}

} // namespace spark3d::ui::desktop
