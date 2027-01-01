#include "vault_impl.hpp"

#include <set>
#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

// --- Working on files ---------------------------------------------------------------------------

void Vault::CheckOut(const User& by, const std::vector<Id>& files, const std::string& computer) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const Id file : files) {
        const FileInfo f = impl_->LiveFile(file);
        if (f.state != State::InWork) {
            throw VaultError(f.path + " is " + NameOf(f.state) +
                             (f.state == State::Released ? ". Choose New Revision to change it." : " and cannot be changed."));
        }
        if (f.checkedOutBy == by.name && f.checkedOutOn == computer) {
            continue;
        }
        if (f.checkedOutBy == by.name) {
            throw VaultError("You have " + f.path + " checked out on the computer " + f.checkedOutOn + ".");
        }
        impl_->NotCheckedOut(f);
        impl_->db.Run("UPDATE files SET locked_by = ?, locked_on = ?, locked_at = ? WHERE id = ?", by.name, computer.substr(0, 200), impl_->Clock(), file);
        impl_->Log(file, by, "Checked out", computer.substr(0, 200));
    }
    all.Commit();
}

void Vault::UndoCheckOut(const User& by, const std::vector<Id>& files) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const Id file : files) {
        const FileInfo f = impl_->File(file);
        if (f.checkedOutBy.empty()) {
            continue;
        }
        if (f.checkedOutBy != by.name && by.role != Role::Administrator) {
            throw VaultError(f.path + " is checked out by " + f.checkedOutBy + ". Only that user or an administrator can undo it.");
        }
        impl_->db.Run("UPDATE files SET locked_by = '', locked_on = '', locked_at = 0 WHERE id = ?", file);
        impl_->Log(file, by, "Undid check-out", f.checkedOutBy == by.name ? std::string() : "of " + f.checkedOutBy);
    }
    all.Commit();
}

std::vector<Id> Vault::CommitFiles(const User& by, const Commit& commit) {
    Need(by, Role::Editor);
    CheckComment(commit.comment);
    if (commit.items.empty()) {
        throw VaultError("There is nothing to check in.");
    }
    Transaction all(impl_->db);
    std::vector<Id> ids;
    std::vector<Id> rows; // 0 where the contents did not change
    for (const auto& item : commit.items) {
        std::error_code failed;
        const auto remote = FindRemote(item.content);
        const auto size = remote ? remote->size : static_cast<std::int64_t>(fs::file_size(ContentPath(item.content), failed));
        if (failed) {
            throw VaultError("The contents of a file did not arrive. Try again.");
        }
        if (item.properties.size() > 100) {
            throw VaultError("A file has too many properties.");
        }
        Id file = item.file;
        Id row = 0;
        if (file == 0) {
            auto parts = PathParts(item.path);
            const std::string name = parts.back();
            parts.pop_back();
            Id folder = 0;
            for (const auto& part : parts) {
                const auto known = impl_->FindFolder(folder, part);
                folder = known ? *known : impl_->MakeFolder(by, folder, part);
            }
            impl_->NeedFreeName(folder, name);
            impl_->db.Run("INSERT INTO files (folder, name, key) VALUES (?, ?, ?)", folder, name, KeyOf(name));
            file = impl_->db.LastId();
            if (commit.keepCheckedOut) {
                impl_->db.Run("UPDATE files SET locked_by = ?, locked_on = ?, locked_at = ? WHERE id = ?", by.name,
                              commit.computer.substr(0, 200), impl_->Clock(), file);
            }
            row = impl_->AddVersion(by, file, item.content, size, commit.comment);
            impl_->Log(file, by, "Added", commit.comment);
        } else {
            const FileInfo f = impl_->LiveFile(file);
            if (f.checkedOutBy != by.name) {
                throw VaultError(f.checkedOutBy.empty() ? f.path + " is not checked out. Check it out first."
                                                        : f.path + " is checked out by " + f.checkedOutBy + ".");
            }
            if (item.baseVersion != f.version) {
                throw VaultError(f.path + " has a newer version in the vault than the one that was changed.");
            }
            if (item.content != f.content) {
                row = impl_->AddVersion(by, file, item.content, size, commit.comment);
                impl_->Log(file, by, "Checked in", "Version " + std::to_string(f.version + 1) + (commit.comment.empty() ? "" : ": " + commit.comment));
            } else {
                impl_->Log(file, by, "Checked in", "Without changes");
            }
            if (!commit.keepCheckedOut) {
                impl_->db.Run("UPDATE files SET locked_by = '', locked_on = '', locked_at = 0 WHERE id = ?", file);
            }
        }
        for (const auto& [name, value] : item.properties) {
            if (row != 0 && !name.empty() && name.size() <= 200 && !value.empty() && value.size() <= 2000) {
                impl_->db.Run("INSERT INTO properties VALUES (?, ?, ?)", row, name, value);
            }
        }
        if (!item.picture.empty()) {
            impl_->StorePicture(item.content, item.picture);
        }
        ids.push_back(file);
        rows.push_back(row);
    }
    // Only now, because the new files can use each other.
    std::vector<Id> changed;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i] == 0) {
            continue;
        }
        for (const auto& path : commit.items[i].uses) {
            const auto part = impl_->FindPath(path);
            if (!part) {
                throw VaultError(impl_->File(ids[i]).path + " uses " + path + ", which is not in the vault. Add it first.");
            }
            if (*part != ids[i]) {
                impl_->db.Run("INSERT OR IGNORE INTO links SELECT ?, id, version FROM files WHERE id = ?", rows[i], *part);
            }
        }
        if (commit.items[i].isCounted) {
            impl_->StoreCounts(rows[i], commit.items[i].counts, commit.items[i].standardParts);
        }
        // What it no longer uses starts anew when it comes back.
        impl_->db.Run("DELETE FROM follows WHERE file = ? AND target NOT IN (SELECT target FROM links WHERE version = ?)", ids[i], rows[i]);
        changed.push_back(ids[i]);
    }
    impl_->NeedNoLoop(changed);
    all.Commit();
    return ids;
}

void Vault::RollBack(const User& by, Id file, int version, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    impl_->NotCheckedOut(f);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + " and cannot be changed.");
    }
    if (version == f.version) {
        throw VaultError("Version " + std::to_string(version) + " is the latest one already.");
    }
    const Id old = impl_->VersionRow(file, version);
    auto links = impl_->db.Query("SELECT f.id FROM links l JOIN files f ON f.id = l.target WHERE l.version = ? AND f.deleted = 1", old);
    if (links.Next()) {
        throw VaultError("That version uses " + impl_->File(links.Number(0)).path + ", which has been deleted. Restore it first.");
    }
    const std::string note = "Back to version " + std::to_string(version) + (comment.empty() ? "" : ": " + comment);
    static_cast<void>(impl_->RepeatVersion(by, file, old, note));
    impl_->NeedNoLoop({file});
    impl_->Log(file, by, "Rolled back", note);
    all.Commit();
}

void Vault::Impl::SetStates(const User& by, const std::vector<Id>& files, State state, const std::string& comment) {
    const std::set<Id> together(files.begin(), files.end());
    std::vector<Id> released;
    for (const Id file : together) {
        const FileInfo f = LiveFile(file);
        if (f.state == state) {
            continue;
        }
        NotCheckedOut(f);
        if (!MayMove(f.state, state, by.role)) {
            throw VaultError(MayMove(f.state, state, Role::Administrator)
                                 ? "This needs the role " + NameOf(Role::Approver) + ", and you have the role " + NameOf(by.role) + "."
                                 : f.path + " is " + NameOf(f.state) + " and cannot become " + NameOf(state) + ".");
        }
        if (state == State::Released || state == State::Obsolete) {
            if (const auto branch = BranchOf(file)) {
                throw VaultError(f.path + " is in a branch. Take the branch over first, and release the main file.");
            }
        }
        if (state == State::Released) {
            if (rules < 2) {
                ReleaseAsBefore(f, together);
            } else {
                NeedReleasedParts(f, together);
                if (f.state != State::Obsolete) {
                    released.push_back(file);
                }
            }
        }
        db.Run("UPDATE files SET state = ? WHERE id = ?", static_cast<Id>(state), file);
        ForgetStage(file);
        Log(file, by, "Changed to " + NameOf(state), "Revision " + f.revision + (comment.empty() ? "" : ": " + comment));
    }
    FixParts(by, released);
    NoteDue(by, released);
}

void Vault::SetState(const User& by, const std::vector<Id>& files, State state, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    std::vector<FileInfo> before;
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        before.push_back(impl_->LiveFile(file));
        impl_->NotInOrder(before.back());
    }
    if (state == State::Released) {
        auto toApprove = before;
        std::erase_if(toApprove, [](const FileInfo& f) { return f.state != State::InWork && f.state != State::InReview; });
        if (const auto problem = impl_->NoSecondPerson(by, toApprove); !problem.empty()) {
            throw VaultError(problem);
        }
        impl_->NeedNotesDone(files);
    }
    impl_->SetStates(by, files, state, comment);
    std::string lines;
    for (const auto& f : before) {
        if (f.state != state) {
            lines += (lines.empty() ? "" : "\n") + f.path + ": version " + std::to_string(f.version) + ", revision " + f.revision + ", " + NameOf(f.state) +
                     " to version " + std::to_string(impl_->File(f.id).version) + ", " + NameOf(state);
        }
    }
    if (!lines.empty()) {
        impl_->Audit(by, "Changed to " + NameOf(state), comment, lines);
    }
    all.Commit();
}

void Vault::Revise(const User& by, const std::vector<Id>& files, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    std::string lines;
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        const FileInfo f = impl_->LiveFile(file);
        if (f.state != State::Released) {
            throw VaultError(f.path + " is " + NameOf(f.state) + ". Only a released file gets a new revision.");
        }
        impl_->NotInOrder(f);
        const std::string next = NextRevision(f.revision);
        impl_->db.Run("UPDATE files SET state = 0, revision = ? WHERE id = ?", next, file);
        impl_->ForgetStage(file);
        impl_->Log(file, by, "Started revision " + next, comment);
        lines += (lines.empty() ? "" : "\n") + f.path + ": revision " + f.revision + " to revision " + next;
    }
    if (!lines.empty()) {
        impl_->Audit(by, "Started a new revision", comment, lines);
    }
    all.Commit();
}

} // namespace spark3d::services::pdm
