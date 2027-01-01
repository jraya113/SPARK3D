// Changes of files in the vault: state, version, name, folder and properties.
#include "pdm_page.hpp"

#include "pdm_comments.hpp"
#include "pdm_design_copy.hpp"
#include "pdm_orders.hpp"
#include "pdm_page_parts.hpp"
#include "pdm_property_edit.hpp"
#include "pdm_release_files.hpp"
#include "pdm_rules.hpp"
#include "pdm_tasks.hpp"
#include "settings.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>
#include <map>

namespace spark3d::ui::desktop {

using namespace detail;
using namespace services::pdm;

void PdmPage::ChangeState(State state) {
    const auto ids = SelectedIds();
    const QString name = StateText(state);
    const QString question = state == State::Released   ? tr("Released files are locked. Comment on the release:")
                             : state == State::Obsolete ? tr("Obsolete files should no longer be used. Why?")
                                                        : tr("Comment:");
    const auto comment = AskComment(tr("Change State to %1").arg(name), question);
    if (comment) {
        Send(tr("Changing the state"), [ids, state, text = comment->toStdString()](PdmSession::Access& access) { access.client->SetState(ids, state, text); },
             tr("Changed the state of %1 to %2.").arg(CountText(static_cast<int>(ids.size())), name));
        if (state == State::Released) {
            releases_->Look(vault_.id);
        }
    }
}

void PdmPage::SetOwnState() {
    const auto ids = SelectedIds();
    session_.Run<VaultSettings>(
        tr("Reading the settings"), [](PdmSession::Access& access) { return access.client->Settings(); },
        [this, ids](const VaultSettings& settings) {
            if (settings.stages.empty()) {
                emit Refused(tr("This vault has only the usual states. An administrator adds others under Vault Settings."));
                return;
            }
            const QString count = CountText(static_cast<int>(ids.size()));
            PdmStageDialog dialog(settings.stages, tr("Sets the state of %1.").arg(count), this);
            if (dialog.exec() == QDialog::Accepted) {
                Send(tr("Changing the state"), [ids, stage = dialog.Stage(), text = dialog.Comment()](PdmSession::Access& access) { access.client->SetStage(ids, stage, text); },
                     tr("Changed the state of %1.").arg(count));
                releases_->Look(vault_.id);
            }
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::ArchiveFolder() {
    const Id archived = folders_.ArchivedWith(folder_);
    const Id folder = archived != 0 ? archived : folder_;
    const QString path = folders_.Path(folder);
    const QString question = archived != 0 ? tr("Bring the folder %1 back from the archive?").arg(path)
                                           : tr("Archive the folder %1? Nobody can change its files until it is brought back, and searches leave them out.").arg(path);
    if (QMessageBox::question(this, tr("Archive"), question) == QMessageBox::Yes) {
        Send(tr("Moving the folder"), [folder, on = archived == 0](PdmSession::Access& access) { access.client->SetArchived(folder, on); },
             archived != 0 ? tr("Brought %1 back.").arg(path) : tr("Archived %1. It is under Archive at the left.").arg(path));
    }
}

void PdmPage::PickVersion(bool rollBack) {
    const auto file = Selected().front()->file;
    const int marked = versions_->currentRow() >= 0 && !versions_->selectedItems().isEmpty()
                           ? versions_->item(versions_->currentRow(), 0)->data(Qt::DisplayRole).toInt()
                           : 0;
    session_.Run<FileDetails>(
        tr("Reading the versions"), [id = file.id](PdmSession::Access& access) { return access.client->Details(id); },
        [this, rollBack, marked, file](const FileDetails& details) {
            QStringList list;
            int current = 0;
            std::vector<int> numbers;
            for (const auto& version : details.versions) {
                if (rollBack && version.number == file.version) {
                    continue; // That is what the file is already.
                }
                if (version.number == marked) {
                    current = static_cast<int>(numbers.size());
                }
                numbers.push_back(version.number);
                list << tr("%1 - %2, %3  %4").arg(version.number).arg(When(version.time), Q(version.author), Q(version.comment));
            }
            if (numbers.empty()) {
                emit Refused(tr("%1 has only one version.").arg(Q(file.path)));
                return;
            }
            bool ok = false;
            const QString title = rollBack ? tr("Roll Back") : tr("Get Version");
            const QString text = rollBack ? tr("Make a new version of %1 that is the same as version:").arg(Q(file.name))
                                          : tr("Get %1, with its parts as they were, in version:").arg(Q(file.name));
            const QString answer = QInputDialog::getItem(this, title, text, list, current, false, &ok);
            if (!ok) {
                return;
            }
            const int version = numbers[static_cast<std::size_t>(std::max<qsizetype>(0, list.indexOf(answer)))];
            if (rollBack) {
                const std::string comment = tr("Same as version %1").arg(version).toStdString();
                Fetch(tr("Rolling back"), [id = file.id, version, comment](Workspace& files) {
                    return files.RollBack(id, version, comment);
                }, tr("The newest version of %1 is now the same as version %2.").arg(Q(file.name)).arg(version));
            } else {
                Fetch(tr("Getting version %1").arg(version), [id = file.id, version](Workspace& files) { return files.Get({id}, version); },
                      tr("%1 is now here in version %2. Get Latest brings the newest one back.").arg(Q(file.name)).arg(version));
            }
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::Rename() {
    const auto selected = Selected();
    bool ok = false;
    if (selected.empty()) {
        const QString old = folders_.Path(folder_).section(QLatin1Char('/'), -1);
        const QString name = QInputDialog::getText(this, tr("Rename Folder"), tr("New name"), QLineEdit::Normal, old, &ok).trimmed();
        if (ok && !name.isEmpty() && name != old) {
            Send(tr("Renaming"), [id = folder_, text = name.toStdString()](PdmSession::Access& access) { access.client->RenameFolder(id, text); },
                 tr("Renamed the folder to %1.").arg(name));
        }
        return;
    }
    const auto file = selected.front()->file;
    const QString old = Q(file.name);
    const QString name = QInputDialog::getText(this, tr("Rename File"), tr("New name"), QLineEdit::Normal, old, &ok).trimmed();
    if (ok && !name.isEmpty() && name != old) {
        Fetch(tr("Renaming"), [id = file.id, text = name.toStdString()](Workspace& files) { return files.Rename(id, text); },
              tr("Renamed %1 to %2.").arg(old, name));
    }
}

void PdmPage::Move() {
    const auto file = Selected().front()->file;
    QStringList list{tr("(top of the vault)")};
    std::map<QString, Id> ids{{list.front(), 0}};
    for (const auto& [folder, path] : folders_.Choices()) {
        list << path;
        ids[path] = folder;
    }
    bool ok = false;
    const QString target = QInputDialog::getItem(this, tr("Move File"), tr("Move %1 to the folder").arg(Q(file.name)), list, 0, false, &ok);
    if (ok) {
        Fetch(tr("Moving"), [id = file.id, folder = ids[target]](Workspace& files) { return files.Move(id, folder); }, tr("Moved %1.").arg(Q(file.name)));
    }
}

void PdmPage::CopyDesign() {
    std::vector<FileInfo> files;
    for (const Row* row : Selected()) {
        files.push_back(row->file);
    }
    PdmDesignCopyDialog dialog(session_, files, this);
    dialog.exec();
    if (dialog.Copied().empty()) {
        return;
    }
    const auto file = std::make_shared<FileInfo>();
    if (Wait(tr("Looking for the copy"), [file, path = dialog.Copied()](PdmSession::Access& access) { *file = access.client->FilesAt({path}).at(0); })) {
        return;
    }
    GoTo(file->folder);
    Tell(tr("The new design is in the vault: %1").arg(Q(file->path)));
}

void PdmPage::EditProperties() {
    const auto save = [this](const PdmPropertyDialog::Changes& changes, const std::string& comment) {
        const auto fetched = std::make_shared<Workspace::Fetched>();
        const auto problem = Wait(tr("Changing properties"), [fetched, changes, comment, open = OpenChanges()](PdmSession::Access& access) {
            access.files->Protect(open);
            *fetched = access.files->ChangeProperties(changes, comment);
        });
        if (!problem) {
            Took(*fetched, tr("Changed the properties of %1.").arg(CountText(static_cast<int>(changes.size()))), false);
        }
        return problem.value_or(QString());
    };
    PdmPropertyDialog dialog(session_, SelectedIds(), save, this);
    dialog.exec();
    Reload();
}

void PdmPage::ShowFound() {
    const QSignalBlocker quiet(search_);
    search_->clear();
    view_ = View::Found;
    folder_ = 0;
    Reload();
}

void PdmPage::ShowComments(const FileInfo& file) {
    PdmCommentsDialog dialog(session_, file, this);
    dialog.exec();
    Reload();
}

void PdmPage::ShowTasks() {
    PdmTasksDialog tasks(session_, this);
    tasks.exec();
    const auto task = tasks.ToShow();
    if (!task) {
        return;
    }
    if (task->order != 0) {
        PdmOrdersDialog dialog(session_, folders_.HighestRole(), {}, this, task->order);
        dialog.exec();
        Reload();
        releases_->Look(vault_.id);
        return;
    }
    session_.Run<std::vector<FileInfo>>(
        tr("Reading the vault"), [id = task->file](PdmSession::Access& access) { return access.client->Files({id}); },
        [this, isNote = task->kind == Task::Kind::AnswerNote](const std::vector<FileInfo>& files) {
            if (files.empty()) {
                return;
            }
            GoTo(files.front().folder);
            if (isNote) {
                ShowComments(files.front());
            }
            session_.Run<bool>({}, [](PdmSession::Access&) { return true; }, [this, id = files.front().id](bool) { // After the list is there
                for (int i = 0; i < table_->rowCount(); ++i) {
                    if (table_->item(i, kName)->data(kIdRole).toLongLong() == id) {
                        table_->selectRow(i);
                    }
                }
            }, [](const Problem&) {});
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::GoTo(Id folder) {
    const QSignalBlocker quiet(search_);
    search_->clear();
    view_ = View::Folder;
    folder_ = folder;
    Reload();
}

void PdmPage::Delete() {
    const auto ids = SelectedIds();
    if (ids.empty()) {
        const QString path = folders_.Path(folder_);
        if (QMessageBox::question(this, tr("Delete Folder"), tr("Delete the empty folder %1?").arg(path)) == QMessageBox::Yes) {
            Send(tr("Deleting"), [id = folder_](PdmSession::Access& access) { access.client->DeleteFolder(id); }, tr("Deleted the folder %1.").arg(path));
        }
        return;
    }
    const int count = static_cast<int>(ids.size());
    if (QMessageBox::question(this, tr("Delete Files"),
                              tr("Delete %1 from the vault? All versions are kept under Deleted Files, and Restore brings them back.").arg(CountText(count))) == QMessageBox::Yes) {
        Send(tr("Deleting"), [ids](PdmSession::Access& access) { access.client->DeleteFiles(ids); }, tr("Deleted %1.").arg(CountText(count)));
    }
}

} // namespace spark3d::ui::desktop
