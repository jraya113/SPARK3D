#include "vault_impl.hpp"

#include "part_counts.hpp"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <utility>

/// Other names and folders for files, also for those that assemblies use. A model names its parts by their files, and the
/// contents of a version never change. So the vault remembers how each version names them, and Workspace corrects the copies.
namespace spark3d::services::pdm {

void Vault::Impl::KeepNames(const std::set<Id>& moving) {
    std::map<Id, std::string> paths;
    const auto pathOf = [&](Id file) -> const std::string& {
        const auto known = paths.find(file);
        return known != paths.end() ? known->second : paths.emplace(file, File(file).path).first->second;
    };
    for (const Id file : moving) {
        std::vector<std::array<Id, 3>> links; // Version, model, part
        for (auto rows = db.Query("SELECT l.version, v.file, l.target FROM links l JOIN versions v ON v.id = l.version WHERE l.target = ?", file); rows.Next();) {
            links.push_back({rows.Number(0), rows.Number(1), rows.Number(2)});
        }
        for (auto rows = db.Query("SELECT l.version, v.file, l.target FROM versions v JOIN links l ON l.version = v.id WHERE v.file = ?", file); rows.Next();) {
            links.push_back({rows.Number(0), rows.Number(1), rows.Number(2)});
        }
        for (const auto& [version, model, part] : links) {
            if (moving.size() == 1 || !moving.contains(model) || !moving.contains(part)) { // Those in one folder stay together.
                db.Run("INSERT OR IGNORE INTO link_names (version, target, name) VALUES (?, ?, ?)", version, part, LinkFrom(pathOf(model), pathOf(part)));
            }
        }
    }
}

std::vector<OldLink> Vault::Impl::OldLinks(Id file, Id version) const {
    std::vector<OldLink> links;
    std::string model;
    for (auto rows = db.Query("SELECT target, name FROM link_names WHERE version = ?", version); rows.Next();) {
        if (model.empty()) {
            model = File(file).path;
        }
        const std::string path = File(rows.Number(0)).path;
        if (std::string name = rows.Text(1); name != LinkFrom(model, path)) {
            links.push_back({std::move(name), path});
        }
    }
    return links;
}

void Vault::Impl::NeedFreeUsers(const FileInfo& f, const std::set<Id>& together) const {
    if (rules < 6) {
        if (const auto user = UserOf(f.id, false, together)) {
            throw VaultError(f.path + " cannot get another name or folder, because " + *user + " uses it or did so in an earlier version.");
        }
        return;
    }
    for (const auto& user : UsedIn(f.id)) {
        if (const FileInfo model = File(user.file); !together.contains(model.id) && !model.checkedOutBy.empty()) {
            throw VaultError(f.path + " cannot get another name or folder now, because " + model.path + " uses it and is checked out by " +
                             model.checkedOutBy + ". It has to be checked in first.");
        }
    }
}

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
        const FileInfo f = impl_->File(file);
        impl_->NotCheckedOut(f);
        impl_->NeedFreeUsers(f, inside);
    }
    if (!inside.empty()) {
        impl_->KeepNames(inside);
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
    impl_->NeedFreeUsers(f);
    if (KeyOf(f.name) != KeyOf(name)) {
        impl_->NeedFreeName(f.folder, name);
    } else if (const auto problem = NameProblem(name)) {
        throw VaultError(*problem);
    }
    const auto ending = [](const std::string& text) { return text.rfind('.') == std::string::npos ? std::string() : text.substr(text.rfind('.')); };
    if (KeyOf(ending(f.name)) != KeyOf(ending(name))) {
        throw VaultError("The ending of the name tells the kind of file. Keep it as in " + f.name + ".");
    }
    impl_->KeepNames({file});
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
    impl_->NeedFreeUsers(f);
    if (impl_->rules < 6 && impl_->db.Query("SELECT l.target FROM links l JOIN versions v ON v.id = l.version WHERE v.file = ?", file).Next()) {
        throw VaultError(f.path + " cannot be moved, because it finds its parts by their folder.");
    }
    impl_->NeedFolder(folder);
    impl_->NeedFreeName(folder, f.name);
    impl_->KeepNames({file});
    impl_->db.Run("UPDATE files SET folder = ? WHERE id = ?", folder, file);
    impl_->Log(file, by, "Moved", f.path + " to " + impl_->FolderPath(folder));
    all.Commit();
}

} // namespace spark3d::services::pdm
