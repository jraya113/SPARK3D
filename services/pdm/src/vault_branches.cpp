// Branches: a change is tried out beside the main version, and then taken over or dropped.
#include "vault_impl.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kBranchColumns = "SELECT b.id, b.name, b.author, b.created, b.closed, b.state, b.folder, "
                                       "(SELECT COUNT(*) FROM branch_files f WHERE f.branch = b.id) FROM branches b ";

Branch ReadBranch(const Statement& row) {
    return {row.Number(0), row.Text(1), row.Text(2), row.Number(3), row.Number(4), static_cast<BranchState>(row.Int(5)), row.Number(6), row.Int(7)};
}

bool NeedsChoice(BranchChange change) { return change == BranchChange::Both || change == BranchChange::Lost; }

} // namespace

Branch Vault::Impl::OpenBranch(Id branch) const {
    auto row = db.Query(std::string(kBranchColumns) + "WHERE b.id = ?", branch);
    if (!row.Next()) {
        throw VaultError("This branch does not exist.");
    }
    auto found = ReadBranch(row);
    if (found.state != BranchState::Open) {
        throw VaultError("The branch " + found.name + (found.state == BranchState::TakenOver ? " was taken over already." : " was dropped."));
    }
    return found;
}

std::optional<std::string> Vault::Impl::BranchOf(Id file) const {
    if (rules < 5) {
        return std::nullopt;
    }
    std::set<Id> folders;
    for (auto rows = db.Query("SELECT folder FROM branches WHERE state = 0"); rows.Next();) {
        folders.insert(rows.Number(0));
    }
    auto row = db.Query("SELECT folder FROM files WHERE id = ?", file);
    Id folder = row.Next() ? row.Number(0) : 0;
    while (folder != 0) {
        if (folders.contains(folder)) {
            return FolderPath(folder);
        }
        auto parent = db.Query("SELECT parent FROM folders WHERE id = ?", folder);
        folder = parent.Next() ? parent.Number(0) : 0;
    }
    return std::nullopt;
}

Id Vault::Impl::FolderFor(const User& by, Id top, const std::string& path, std::string& name) {
    auto parts = PathParts(path);
    name = parts.back();
    parts.pop_back();
    for (const auto& part : parts) {
        const auto known = FindFolder(top, part);
        top = known ? *known : MakeFolder(by, top, part);
    }
    return top;
}

Id Vault::Impl::CopyFile(const User& by, const FetchItem& from, Id top, const std::string& path, const std::string& comment) {
    std::string name;
    const Id folder = FolderFor(by, top, path, name);
    NeedFreeName(folder, name);
    const Id row = VersionRow(from.file, from.version);
    db.Run("INSERT INTO files (folder, name, key, revision) SELECT ?, ?, ?, revision FROM versions WHERE id = ?", folder, name, KeyOf(name), row);
    const Id file = db.LastId();
    static_cast<void>(AddVersion(by, file, from.content, from.size, comment));
    return file;
}

void Vault::Impl::CopyFacts(Id from, Id to, const std::map<Id, Id>& instead) {
    db.Run("INSERT INTO properties SELECT ?, name, value FROM properties WHERE version = ?", to, from);
    db.Run("INSERT INTO standard_parts SELECT ?, key, quantity FROM standard_parts WHERE version = ?", to, from);
    db.Run("INSERT INTO counted_versions SELECT ? FROM counted_versions WHERE version = ?", to, from);
    std::vector<Id> targets;
    for (auto links = db.Query("SELECT target FROM links WHERE version = ?", from); links.Next();) {
        targets.push_back(links.Number(0));
    }
    for (const Id target : targets) {
        const auto other = instead.find(target);
        const Id part = other == instead.end() ? target : other->second;
        db.Run("INSERT INTO links SELECT ?, id, version FROM files WHERE id = ?", to, part);
        db.Run("INSERT INTO link_counts SELECT ?, ?, quantity FROM link_counts WHERE version = ? AND target = ?", to, part, from, target);
        db.Run("INSERT INTO link_names SELECT ?, ?, name FROM link_names WHERE version = ? AND target = ?", to, part, from, target);
    }
}

std::vector<BranchFile> Vault::Impl::BranchFiles(const Branch& branch) const {
    std::vector<BranchFile> files;
    std::set<Id> known;
    for (auto rows = db.Query("SELECT file, origin, base FROM branch_files WHERE branch = ?", branch.id); rows.Next();) {
        known.insert(rows.Number(0));
        const FileInfo f = File(rows.Number(0));
        if (f.deleted) {
            continue; // Not wanted in the branch. The main file stays.
        }
        const FileInfo origin = File(rows.Number(1));
        BranchFile item{f.id, origin.id, origin.path, BranchChange::Same, f.version, rows.Int(2), origin.version, f.checkedOutBy};
        auto base = db.Query("SELECT content FROM versions WHERE id = ?", VersionRow(origin.id, item.baseVersion));
        base.Next();
        if (f.content != base.Text(0) && f.content != origin.content) {
            item.change = origin.deleted ? BranchChange::Lost : origin.content == base.Text(0) ? BranchChange::Changed : BranchChange::Both;
        }
        files.push_back(std::move(item));
    }
    const std::string top = FolderPath(branch.folder);
    const std::function<void(Id)> look = [&](Id folder) {
        for (const auto& f : Read(db.Query(std::string(kFileColumns) + "WHERE f.folder = ? AND f.deleted = 0", folder))) {
            if (!known.contains(f.id)) {
                const std::string path = f.path.substr(top.size());
                const auto taken = FindPath(path);
                files.push_back({f.id, 0, path, BranchChange::New, f.version, 0, taken ? File(*taken).version : 0, f.checkedOutBy});
            }
        }
        for (auto folders = db.Query("SELECT id FROM folders WHERE parent = ?", folder); folders.Next();) {
            look(folders.Number(0));
        }
    };
    look(branch.folder);
    std::ranges::sort(files, {}, &BranchFile::path);
    return files;
}

void Vault::Impl::CopyIntoBranch(const User& by, const Branch& branch, const std::vector<FetchItem>& list) {
    std::map<Id, Id> copies; // Those that the branch has already come first.
    for (auto rows = db.Query("SELECT b.origin, b.file FROM branch_files b JOIN files f ON f.id = b.file WHERE b.branch = ? AND f.deleted = 0", branch.id); rows.Next();) {
        copies.emplace(rows.Number(0), rows.Number(1));
    }
    std::vector<FetchItem> added;
    for (const auto& item : list) {
        if (const auto other = BranchOf(item.file)) {
            throw VaultError(item.path + " is in a branch already. Choose files of the main version.");
        }
        if (copies.contains(item.file)) {
            continue;
        }
        const Id copy = CopyFile(by, item, branch.folder, item.path, "Branch " + branch.name + " from version " + std::to_string(item.version));
        copies.emplace(item.file, copy);
        db.Run("INSERT INTO branch_files (branch, file, origin, base) VALUES (?, ?, ?, ?)", branch.id, copy, item.file, static_cast<Id>(item.version));
        Log(copy, by, "Added to branch", branch.name);
        Log(item.file, by, "Added to branch", branch.name);
        added.push_back(item);
    }
    for (const auto& item : added) { // Only now, because they use each other.
        CopyFacts(VersionRow(item.file, item.version), VersionRow(copies.at(item.file), 1), copies);
    }
}

void Vault::Impl::NeedSamePlaces(const Branch& branch, const BranchFile& item) const {
    const std::string top = FolderPath(branch.folder);
    const FileInfo f = File(item.file);
    const auto links = Uses(f.id);
    if (links.empty()) {
        return;
    }
    // A model names its parts by the way from its own folder to theirs, and that text is taken over as it is.
    const auto needPlace = [&](const std::string& path, const std::string& main) {
        if (KeyOf(path.substr(top.size())) != KeyOf(main)) {
            throw VaultError(f.path + " would not find its parts in the main version, because " + path + " is " + main +
                             " there. Give both the same name and folder first.");
        }
    };
    needPlace(f.path, item.path);
    for (const auto& link : links) {
        if (!link.path.starts_with(top)) {
            throw VaultError(f.path + " uses " + link.path + " from outside the branch. Add that file to the branch, and use the one there.");
        }
        auto origin = db.Query("SELECT origin FROM branch_files WHERE branch = ? AND file = ?", branch.id, link.file);
        if (origin.Next()) {
            needPlace(link.path, File(origin.Number(0)).path);
        }
    }
}

void Vault::Impl::CloseBranch(const User& by, const Branch& branch, BranchState state) {
    for (const auto& item : BranchFiles(branch)) {
        db.Run("UPDATE files SET deleted = 1, locked_by = '', locked_on = '', locked_at = 0 WHERE id = ?", item.file);
        Log(item.file, by, state == BranchState::TakenOver ? "Taken over" : "Dropped with the branch", branch.name);
    }
    db.Run("UPDATE branches SET state = ?, closed = ? WHERE id = ?", static_cast<Id>(state), Clock(), branch.id);
}

std::vector<BranchFile> Vault::Impl::ToTakeOver(const Branch& branch, const BranchChoice& choice) const {
    std::vector<BranchFile> files;
    std::string open;
    for (const auto& item : BranchFiles(branch)) {
        if (!item.checkedOutBy.empty()) {
            throw VaultError(File(item.file).path + " is checked out by " + item.checkedOutBy + ". Check it in first.");
        }
        const bool leaves = std::ranges::find(choice.leave, item.file) != choice.leave.end();
        if (item.change == BranchChange::Same || (NeedsChoice(item.change) && leaves)) {
            continue;
        }
        if (NeedsChoice(item.change) && std::ranges::find(choice.take, item.file) == choice.take.end()) {
            open += (open.empty() ? "" : ", ") + item.path;
            continue;
        }
        if (item.change == BranchChange::Lost) {
            throw VaultError(item.path + " was deleted from the vault. Restore it first, or leave the change out.");
        }
        if (item.change == BranchChange::New && item.mainVersion != 0) {
            throw VaultError(item.path + " was added to the main version too. Give the one in the branch another name.");
        }
        if (item.change != BranchChange::New) {
            const FileInfo f = File(item.origin);
            NotCheckedOut(f);
            if (f.state != State::InWork) {
                throw VaultError(f.path + " is " + NameOf(f.state) +
                                 (f.state == State::Released ? ". Choose New Revision for it first." : ". Set it back to work first."));
            }
        }
        NeedSamePlaces(branch, item);
        files.push_back(item);
    }
    if (!open.empty()) {
        throw VaultError("Changed in the branch and in the main version: " + open + ". Choose which one to keep.");
    }
    return files;
}

std::set<Id> Vault::Impl::ClosedFolders() const {
    std::set<Id> closed;
    const std::function<bool(Id, std::set<Id>&)> isEmpty = [&](Id folder, std::set<Id>& all) {
        all.insert(folder);
        if (db.Query("SELECT 1 FROM files WHERE folder = ? AND deleted = 0", folder).Next()) {
            return false;
        }
        for (auto inside = db.Query("SELECT id FROM folders WHERE parent = ?", folder); inside.Next();) {
            if (!isEmpty(inside.Number(0), all)) {
                return false;
            }
        }
        return true;
    };
    for (auto rows = db.Query("SELECT folder FROM branches WHERE state != 0"); rows.Next();) {
        std::set<Id> all;
        if (isEmpty(rows.Number(0), all)) {
            closed.merge(all);
        }
    }
    return closed;
}

// --- What users do with them --------------------------------------------------------------------

std::vector<Branch> Vault::Branches() const {
    std::vector<Branch> branches;
    for (auto rows = impl_->db.Query(std::string(kBranchColumns) + "ORDER BY b.state != 0, b.id DESC"); rows.Next();) {
        branches.push_back(ReadBranch(rows));
    }
    return branches;
}

std::vector<BranchFile> Vault::FilesOfBranch(Id branch) const { return impl_->BranchFiles(impl_->OpenBranch(branch)); }

Id Vault::StartBranch(const User& by, const std::string& name, const std::vector<Id>& files) {
    Need(by, Role::Editor);
    if (files.empty()) {
        throw VaultError("Choose the files first.");
    }
    Transaction all(impl_->db);
    const auto list = FetchList(files, 0);
    const auto known = impl_->FindFolder(0, kBranchFolder);
    if (known && impl_->FindFolder(*known, name)) {
        throw VaultError("There is or was a branch with the name " + name + ". Choose another name.");
    }
    const Id top = impl_->MakeFolder(by, known ? *known : impl_->MakeFolder(by, 0, kBranchFolder), name);
    impl_->db.Run("INSERT INTO branches (name, author, created, closed, state, folder) VALUES (?, ?, ?, 0, 0, ?)", name, by.name, impl_->Clock(), top);
    const Id branch = impl_->db.LastId();
    impl_->Log(0, by, "Started branch", name);
    impl_->CopyIntoBranch(by, impl_->OpenBranch(branch), list);
    all.Commit();
    return branch;
}

void Vault::AddToBranch(const User& by, Id branch, const std::vector<Id>& files) {
    Need(by, Role::Editor);
    if (files.empty()) {
        throw VaultError("Choose the files first.");
    }
    Transaction all(impl_->db);
    const Branch to = impl_->OpenBranch(branch);
    impl_->CopyIntoBranch(by, to, FetchList(files, 0));
    impl_->Log(0, by, "Added files to branch", to.name);
    all.Commit();
}

void Vault::TakeOver(const User& by, Id branch, const BranchChoice& choice, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    const Branch from = impl_->OpenBranch(branch);
    const auto files = impl_->ToTakeOver(from, choice);
    if (files.empty()) {
        throw VaultError("The branch " + from.name + " changes nothing in the main version. Drop it when you no longer need it.");
    }
    std::map<Id, Id> instead; // What the assemblies use in the main version
    for (const auto& item : impl_->BranchFiles(from)) {
        if (item.origin != 0) {
            instead.emplace(item.file, item.origin);
        }
    }
    const std::string note = "From the branch " + from.name + (comment.empty() ? "" : ": " + comment);
    std::vector<Id> changed;
    std::string lines;
    for (const auto& item : files) {
        const FileInfo f = impl_->File(item.file);
        Id file = item.origin;
        if (file == 0) {
            file = impl_->CopyFile(by, {f.id, f.path, f.version, f.content, f.size}, 0, item.path, note);
            instead.emplace(item.file, file);
        } else {
            static_cast<void>(impl_->AddVersion(by, file, f.content, f.size, note));
        }
        const int version = impl_->File(file).version;
        impl_->Log(file, by, "Took over a branch", note);
        lines += (lines.empty() ? "" : "\n") + item.path + ": version " + std::to_string(item.origin == 0 ? 0 : item.mainVersion) + " to version " +
                 std::to_string(version);
        changed.push_back(file);
    }
    for (std::size_t i = 0; i < files.size(); ++i) { // Only now, because they use each other.
        const Id row = impl_->VersionRow(changed[i], impl_->File(changed[i]).version);
        impl_->CopyFacts(impl_->VersionRow(files[i].file, files[i].version), row, instead);
        impl_->db.Run("DELETE FROM follows WHERE file = ? AND target NOT IN (SELECT target FROM links WHERE version = ?)", changed[i], row);
        auto gone = impl_->db.Query("SELECT f.id FROM links l JOIN files f ON f.id = l.target WHERE l.version = ? AND f.deleted = 1", row);
        if (gone.Next()) {
            throw VaultError(files[i].path + " uses " + impl_->File(gone.Number(0)).path + ", which was deleted from the vault. Restore it first.");
        }
    }
    impl_->NeedNoLoop(changed);
    impl_->CloseBranch(by, from, BranchState::TakenOver);
    impl_->Log(0, by, "Took over branch", from.name);
    impl_->Audit(by, "Took over the branch " + from.name, comment, lines);
    all.Commit();
}

void Vault::DropBranch(const User& by, Id branch) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const Branch from = impl_->OpenBranch(branch);
    for (const auto& item : impl_->BranchFiles(from)) {
        if (!item.checkedOutBy.empty() && item.checkedOutBy != by.name) {
            throw VaultError(impl_->File(item.file).path + " is checked out by " + item.checkedOutBy + ".");
        }
    }
    impl_->CloseBranch(by, from, BranchState::Dropped);
    impl_->Log(0, by, "Dropped branch", from.name);
    all.Commit();
}

} // namespace spark3d::services::pdm
