#include "vault_impl.hpp"

#include <functional>
#include <set>

/// Other names and folders for files.
namespace spark3d::services::pdm {

void Vault::RenameFolder(const User& by, Id folder, const std::string& name) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    auto row = impl_->db.Query("SELECT parent, name FROM folders WHERE id = ?", folder);
    if (!row.Next()) {
        throw VaultError("The folder is no longer in the vault.");
    }
    const Id parent = row.Number(0);
    const std::string old = impl_->FolderPath(folder);
    if (KeyOf(row.Text(1)) != KeyOf(name)) {
        impl_->NeedFreeName(parent, name);
    } else if (const auto problem = NameProblem(name)) {
        throw VaultError(*problem);
    }
    // A model outside names its parts inside by this folder.
    std::set<Id> inside;
    const std::function<void(Id)> collect = [&](Id at) {
        auto files = impl_->db.Query("SELECT id FROM files WHERE folder = ? AND deleted = 0", at);
        while (files.Next()) {
            inside.insert(files.Number(0));
        }
        auto folders = impl_->db.Query("SELECT id FROM folders WHERE parent = ?", at);
        while (folders.Next()) {
            collect(folders.Number(0));
        }
    };
    collect(folder);
    for (const Id file : inside) {
        impl_->NotCheckedOut(impl_->File(file));
        if (const auto user = impl_->UserOf(file, false, inside)) {
            throw VaultError(old + " cannot get another name, because " + *user + " uses a part in it.");
        }
    }
    impl_->db.Run("UPDATE folders SET name = ?, key = ? WHERE id = ?", name, KeyOf(name), folder);
    impl_->Log(0, by, "Renamed folder", old + " to " + name);
    all.Commit();
}

void Vault::RenameFile(const User& by, Id file, const std::string& name) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    if (f.name == name) {
        return;
    }
    impl_->NotCheckedOut(f);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + " and cannot get another name.");
    }
    if (const auto user = impl_->UserOf(file, false)) {
        throw VaultError(f.path + " cannot get another name, because " + *user + " uses it or did so in an earlier version.");
    }
    if (KeyOf(f.name) != KeyOf(name)) {
        impl_->NeedFreeName(f.folder, name);
    } else if (const auto problem = NameProblem(name)) {
        throw VaultError(*problem);
    }
    const auto ending = [](const std::string& text) { return text.rfind('.') == std::string::npos ? std::string() : text.substr(text.rfind('.')); };
    if (KeyOf(ending(f.name)) != KeyOf(ending(name))) {
        throw VaultError("The ending of the name tells the kind of file. Keep it as in " + f.name + ".");
    }
    impl_->db.Run("UPDATE files SET name = ?, key = ? WHERE id = ?", name, KeyOf(name), file);
    impl_->Log(file, by, "Renamed", f.name + " to " + name);
    all.Commit();
}

void Vault::MoveFile(const User& by, Id file, Id folder) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    if (f.folder == folder) {
        return;
    }
    impl_->NotCheckedOut(f);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + " and cannot be moved.");
    }
    if (const auto user = impl_->UserOf(file, false)) {
        throw VaultError(f.path + " cannot be moved, because " + *user + " uses it or did so in an earlier version.");
    }
    if (impl_->db.Query("SELECT l.target FROM links l JOIN versions v ON v.id = l.version WHERE v.file = ?", file).Next()) {
        throw VaultError(f.path + " cannot be moved, because it finds its parts by their folder.");
    }
    impl_->NeedFolder(folder);
    impl_->NeedFreeName(folder, f.name);
    impl_->db.Run("UPDATE files SET folder = ? WHERE id = ?", folder, file);
    impl_->Log(file, by, "Moved", f.path + " to " + impl_->FolderPath(folder));
    all.Commit();
}

} // namespace spark3d::services::pdm
