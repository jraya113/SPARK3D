// Files on their way into the vault and out of it.
#include "pdm_page.hpp"

#include "file_path.hpp"
#include "pdm_dialogs.hpp"
#include "pdm_page_parts.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>

#include <algorithm>
#include <functional>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using namespace services::pdm;

void PdmPage::Send(const QString& title, std::function<void(PdmSession::Access&)> work, const QString& done) {
    session_.Run<bool>(
        title, [work = std::move(work)](PdmSession::Access& access) { work(access); return true; },
        [this, done](bool) {
            Tell(done);
            Reload();
        },
        [this](const Problem& problem) {
            Fail(problem);
            Reload();
        });
}

std::set<std::filesystem::path> PdmPage::OpenChanges(const std::set<QString>& except) const {
    std::set<std::filesystem::path> changed;
    for (const auto& file : host_.openFiles(true)) {
        if (std::ranges::none_of(except, [&](const QString& other) { return QFileInfo(file) == QFileInfo(other); })) {
            changed.insert(std::filesystem::weakly_canonical(ToPath(file)));
        }
    }
    return changed;
}

void PdmPage::Fetch(const QString& title, std::function<Workspace::Fetched(Workspace&)> work, const QString& done, std::function<void()> after,
                    bool dropChanges) {
    std::set<QString> dropped;
    if (dropChanges) {
        for (const auto* row : Selected()) {
            dropped.insert(HerePath(row->file.path));
        }
    }
    session_.Run<Workspace::Fetched>(
        title,
        [this, title, work = std::move(work), open = OpenChanges(dropped)](PdmSession::Access& access) {
            auto& files = *access.files;
            files.Protect(open);
            files.SetProgress([this, title](const std::string& file, int number, int all) {
                emit session_.Progress(tr("%1: %2 (%3 of %4)").arg(title, Q(file)).arg(number).arg(all));
            });
            return work(files);
        },
        [this, done, after = std::move(after), dropChanges](const Workspace::Fetched& fetched) {
            Took(fetched, done, dropChanges);
            Reload();
            if (after) {
                after();
            }
        },
        [this](const Problem& problem) {
            Fail(problem);
            Reload();
        });
}

void PdmPage::Took(const Workspace::Fetched& fetched, const QString& done, bool dropChanges) {
    for (const auto& [from, to] : fetched.moved) {
        host_.moved(Q(from), Q(to));
    }
    const auto modified = OpenChanges();
    for (const auto& open : host_.openFiles(false)) {
        if (std::ranges::any_of(fetched.changed, [&](const auto& file) { return IsCopyOf(open, file); }) &&
            (dropChanges || !modified.contains(std::filesystem::weakly_canonical(ToPath(open))))) {
            host_.reload(open, open);
        }
    }
    if (!fetched.changed.empty()) {
        host_.updateParts();
    }
    if (!fetched.kept.empty()) {
        QStringList kept;
        for (const auto& file : fetched.kept) {
            kept << Q(file);
        }
        Tell(tr("These files were changed on this computer and stay as they are: %1.").arg(kept.join(QStringLiteral(", "))));
    } else {
        Tell(done);
    }
}

void PdmPage::AddFiles(const std::vector<std::filesystem::path>& files, const QString& document) {
    using Plan = std::vector<Workspace::NewFile>;
    session_.Run<Plan>(
        tr("Looking for the parts"),
        [files, folder = folders_.Path(folder_).toStdString()](PdmSession::Access& access) { return access.files->PlanAdd(files, folder); },
        [this, document](const Plan& plan) {
            std::vector<PdmCheckInDialog::Row> rows;
            for (const auto& file : plan) {
                rows.push_back({file.known ? tr("%1 (already in the vault)").arg(Q(file.path)) : Q(file.path)});
            }
            PdmCheckInDialog dialog(tr("Add to the Vault"), tr("Add"), rows, !document.isEmpty(), this);
            if (dialog.exec() != QDialog::Accepted) {
                return;
            }
            QString copy; // Where the document is from now on
            for (const auto& file : plan) {
                if (IsCopyOf(document, file.source)) {
                    copy = root_ + QLatin1Char('/') + Q(file.path);
                }
            }
            const QString done = tr("Added %1.").arg(CountText(static_cast<int>(plan.size())));
            session_.Run<bool>(
                tr("Adding files"),
                [this, plan, comment = dialog.Comment().toStdString(), keep = dialog.Keeps()](PdmSession::Access& access) {
                    access.files->Add(plan, comment, keep);
                    TakeNumbers(access);
                    return true;
                },
                [this, document, copy, done](bool) {
                    if (!copy.isEmpty() && !OpenChanges().contains(std::filesystem::weakly_canonical(ToPath(document)))) {
                        host_.reload(document, copy);
                    }
                    Tell(copy.isEmpty() ? done : done + QLatin1Char(' ') + tr("You now work on the copy in %1.").arg(QDir::toNativeSeparators(copy)));
                    Reload();
                },
                [this](const Problem& problem) {
                    Fail(problem);
                    Reload();
                });
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::CheckIn() {
    std::vector<FileInfo> chosen;
    for (const auto* row : Selected()) {
        if (row->file.checkedOutOn != ThisComputer()) {
            emit Refused(tr("%1 is checked out on the computer %2. Check it in there.").arg(Q(row->file.path), Q(row->file.checkedOutOn)));
            return;
        }
        chosen.push_back(row->file);
    }
    for (const auto& file : chosen) {
        if (!host_.saveFile(HerePath(file.path))) {
            return;
        }
    }
    session_.Run<std::vector<FileInfo>>(
        tr("Looking for changed parts"), [ids = SelectedIds()](PdmSession::Access& access) { return access.files->CheckedOutParts(ids); },
        [this, chosen](const std::vector<FileInfo>& parts) {
            std::vector<PdmCheckInDialog::Row> rows;
            for (const auto& file : chosen) {
                rows.push_back({Q(file.path)});
            }
            for (const auto& file : parts) {
                rows.push_back({Q(file.path), true});
            }
            PdmCheckInDialog dialog(tr("Check In"), tr("Check In"), rows, false, this);
            if (dialog.exec() != QDialog::Accepted) {
                return;
            }
            auto all = chosen;
            all.insert(all.end(), parts.begin(), parts.end());
            std::vector<Id> ids;
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (!dialog.IsChosen(static_cast<int>(i))) {
                    continue;
                }
                if (!host_.saveFile(HerePath(all[i].path))) {
                    return;
                }
                ids.push_back(all[i].id);
            }
            struct Result {
                std::vector<std::string> added;
                std::vector<std::string> unchanged;
            };
            session_.Run<Result>(
                tr("Checking in"),
                [this, ids, comment = dialog.Comment().toStdString(), keep = dialog.Keeps()](PdmSession::Access& access) {
                    Result result;
                    result.added = access.files->CheckIn(ids, comment, keep, &result.unchanged);
                    TakeNumbers(access);
                    return result;
                },
                [this, count = static_cast<int>(ids.size())](const Result& result) {
                    const auto list = [](const std::vector<std::string>& files) {
                        QStringList names;
                        for (const auto& file : files) {
                            names << Q(file);
                        }
                        return names.join(QStringLiteral(", "));
                    };
                    QString done = tr("Checked in %1.").arg(CountText(count));
                    if (!result.added.empty()) {
                        done += QLatin1Char(' ') + tr("New in the vault: %1.").arg(list(result.added));
                    }
                    if (!result.unchanged.empty()) {
                        done += QLatin1Char(' ') + tr("No changes, so no new version and no comment: %1.").arg(list(result.unchanged));
                    }
                    Tell(done);
                    Reload();
                },
                [this](const Problem& problem) {
                    Fail(problem);
                    Reload();
                });
        },
        [this](const Problem& problem) { Fail(problem); });
}

std::optional<QString> PdmPage::AskComment(const QString& title, const QString& text) {
    bool ok = false;
    const QString comment = QInputDialog::getText(this, title, text, QLineEdit::Normal, {}, &ok);
    return ok ? std::optional(comment.trimmed()) : std::nullopt;
}

std::optional<QString> PdmPage::Wait(const QString& title, std::function<void(PdmSession::Access&)> work) {
    QEventLoop wait;
    std::optional<QString> reason;
    session_.Run<bool>(
        title,
        [work = std::move(work)](PdmSession::Access& access) {
            work(access);
            return true;
        },
        [&](bool) { wait.quit(); },
        [&](const Problem& problem) {
            reason = QString::fromUtf8(problem.what());
            Fail(problem);
            wait.quit();
        });
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
    QGuiApplication::restoreOverrideCursor();
    return reason;
}

std::optional<QString> PdmPage::CheckOutForSave(Id file) {
    const auto reason = Wait(tr("Checking out"), [file, open = OpenChanges()](PdmSession::Access& access) {
        auto others = open;
        for (const auto& info : access.client->Files({file})) {
            others.erase(access.files->PathOf(info.path));
            if (access.files->StateOf(info) == LocalState::Outdated) {
                throw Problem("The vault has another version of " + info.path + " than the one you changed. Save your changes under another name.");
            }
        }
        access.files->Protect(others);
        static_cast<void>(access.files->CheckOut({file}));
    });
    Reload();
    return reason;
}

PdmPage::NewFile PdmPage::PlaceForNew() const {
    if (!connected_) {
        return KnowsVault() ? NewFile::NotConnected : NewFile::NoVault;
    }
    if (!MayEdit()) {
        return NewFile::MayNotAdd;
    }
    std::error_code failed;
    const auto root = std::filesystem::weakly_canonical(ToPath(root_), failed);
    const bool all = std::ranges::all_of(host_.usedFiles(), [&](const QString& file) {
        const auto place = std::filesystem::weakly_canonical(ToPath(file), failed).lexically_relative(root);
        return !place.empty() && *place.begin() != "..";
    });
    return all ? NewFile::Ready : NewFile::UsesOthers;
}

PdmPage::Id PdmPage::FolderForNew() const {
    const auto inVault = [this](const std::vector<QString>& files) {
        std::vector<QString> paths;
        for (const auto& file : files) {
            if (const QString path = QDir::fromNativeSeparators(file); path.startsWith(root_ + QLatin1Char('/'), Qt::CaseInsensitive)) {
                paths.push_back(path.mid(root_.size() + 1));
            }
        }
        return paths;
    };
    return folders_.PlaceForNew(inVault(host_.usedFiles()), inVault(host_.openFiles(false)), lastSaved_).value_or(folder_);
}

bool PdmPage::SaveNew(QWidget* parent) {
    std::vector<PdmNewFileDialog::Folder> folders{{0, QString()}};
    for (const auto& [folder, path] : folders_.Choices()) {
        folders.push_back({folder, path});
    }
    const auto placeOf = [this](const QString& name, const QString& folder) {
        const QString file = host_.withEnding(name);
        if (folder.isEmpty()) {
            return file;
        }
        return QString(folder + QLatin1Char('/') + file);
    };
    const auto problemWith = [&](const QString& name, const QString& folder) -> QString {
        if (!connected_) { // A look at another name can have ended it.
            return tr("The vault is no longer connected. Connect again in the Spark Vault tab.");
        }
        if (const auto problem = services::pdm::NameProblem(host_.withEnding(name).toStdString())) {
            return Q(*problem);
        }
        const std::string place = placeOf(name, folder).toStdString();
        // Other files can still ask for the old name, and would then find the new file.
        auto names = package::OldNamesOf(place);
        names.insert(names.begin(), place);
        for (const auto& each : names) {
            if (QFileInfo::exists(HerePath(each))) {
                return tr("%1 is there already. Choose another name.").arg(Q(each));
            }
        }
        std::vector<FileInfo> taken;
        const auto reason = Wait(tr("Looking at the name"), [&](PdmSession::Access& access) { taken = access.client->FilesAt(names); });
        return reason ? *reason : taken.empty() ? QString() : tr("The vault has a file %1 already. Choose another name.").arg(Q(taken.front().path));
    };
    PdmNewFileDialog dialog(VaultName(), host_.newName(), folders, FolderForNew(), problemWith, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    const QString place = placeOf(dialog.Name(), dialog.FolderPath());
    const QString file = HerePath(place.toStdString());
    if (!QDir().mkpath(QFileInfo(file).absolutePath())) {
        QMessageBox::critical(parent, tr("Save"), tr("The folder %1 cannot be made.").arg(QDir::toNativeSeparators(QFileInfo(file).absolutePath())));
        return false;
    }
    if (!host_.saveAs(file)) {
        return false;
    }
    lastSaved_ = dialog.FolderPath();
    std::size_t others = 0; // Parts that were in the folder and not in the vault yet
    const auto reason = Wait(tr("Adding files"), [&](PdmSession::Access& access) {
        const auto plan = access.files->PlanAdd({ToPath(file)}, {});
        others = static_cast<std::size_t>(std::ranges::count(plan, false, &Workspace::NewFile::known)) - 1;
        access.files->Add(plan, dialog.Comment().toStdString(), dialog.Keeps());
        TakeNumbers(access);
    });
    if (reason) {
        QMessageBox::warning(parent, tr("Save"), tr("%1 is saved on this device, but it is not in the vault yet. %2 Try again with Add This Document in the Spark Vault tab.")
                                                     .arg(QDir::toNativeSeparators(file), *reason));
    } else {
        const QString done = tr("Saved %1 into the vault %2.").arg(place, VaultName());
        Tell(others == 0 ? done : done + QLatin1Char(' ') + tr("Parts that it uses went along: %1.").arg(others));
    }
    Reload();
    return true;
}

} // namespace spark3d::ui::desktop
