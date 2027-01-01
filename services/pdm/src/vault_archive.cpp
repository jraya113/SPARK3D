// Folders of old projects that are put away.
#include "vault_impl.hpp"

#include <algorithm>
#include <set>

namespace spark3d::services::pdm {

std::set<Id> Vault::Impl::ArchivedFolders() const {
    std::set<Id> archived;
    for (auto rows = db.Query("SELECT folder FROM archived_folders"); rows.Next();) {
        archived.insert(rows.Number(0));
    }
    if (archived.empty()) {
        return archived;
    }
    std::vector<std::pair<Id, Id>> folders; // With their parents
    for (auto rows = db.Query("SELECT id, parent FROM folders"); rows.Next();) {
        folders.emplace_back(rows.Number(0), rows.Number(1));
    }
    for (bool more = true; more;) {
        more = false;
        for (const auto& [folder, parent] : folders) {
            more = (archived.contains(parent) && archived.insert(folder).second) || more;
        }
    }
    return archived;
}

std::vector<ArchivedFolder> Vault::Archive() const {
    std::vector<ArchivedFolder> archive;
    auto rows = impl_->db.Query("SELECT folder, user, time FROM archived_folders ORDER BY time DESC, folder");
    while (rows.Next()) {
        std::string path = impl_->FolderPath(rows.Number(0));
        path.pop_back(); // The "/"
        archive.push_back({rows.Number(0), std::move(path), rows.Text(1), rows.Number(2)});
    }
    return archive;
}

void Vault::NeedNoArchive(const std::vector<Id>& folders) const {
    const auto archived = impl_->ArchivedFolders();
    for (const Id folder : folders) {
        if (archived.contains(folder)) {
            throw VaultError(impl_->FolderPath(folder) + " is archived. Bring it back from the archive to change something there.");
        }
    }
}

void Vault::SetArchived(const User& by, Id folder, bool on) {
    Need(by, Role::Approver);
    if (folder == 0) {
        throw VaultError("The whole vault cannot be archived.");
    }
    impl_->NeedFolder(folder);
    const bool isOwn = impl_->db.Query("SELECT 1 FROM archived_folders WHERE folder = ?", folder).Next();
    if (isOwn == on) {
        return; // Someone else was faster.
    }
    Transaction all(impl_->db);
    if (!on) {
        impl_->db.Run("DELETE FROM archived_folders WHERE folder = ?", folder);
        impl_->Log(0, by, "Brought a folder back from the archive", impl_->FolderPath(folder));
        all.Commit();
        return;
    }
    NeedNoArchive({folder});
    impl_->db.Run("INSERT INTO archived_folders (folder, user, time) VALUES (?, ?, ?)", folder, by.name, impl_->Clock());
    const auto archived = impl_->ArchivedFolders();
    for (const auto& f : CheckedOutFiles()) {
        if (archived.contains(f.folder)) {
            throw VaultError(f.path + " is checked out by " + f.checkedOutBy + ".");
        }
    }
    auto rows = impl_->db.Query("SELECT i.file, o.title FROM order_files i JOIN change_orders o ON o.id = i.change_order WHERE o.state < ?", static_cast<Id>(OrderState::Released));
    while (rows.Next()) {
        if (const FileInfo f = impl_->File(rows.Number(0)); archived.contains(f.folder)) {
            throw VaultError(f.path + " is in the open change order " + rows.Text(1) + ".");
        }
    }
    impl_->Log(0, by, "Archived a folder", impl_->FolderPath(folder));
    all.Commit();
}

} // namespace spark3d::services::pdm
