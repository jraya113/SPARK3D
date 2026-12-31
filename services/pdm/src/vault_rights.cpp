// The roles that users have in single folders.
#include "folder_roles.hpp"
#include "vault_impl.hpp"

#include <algorithm>
#include <set>

namespace spark3d::services::pdm {

std::vector<FolderRight> Vault::RightsOfFolder(const User& by, Id folder) const {
    Need(by, Role::Administrator);
    impl_->NeedFolder(folder);
    std::vector<FolderRight> rights;
    auto rows = impl_->db.Query("SELECT user, role FROM folder_rights WHERE folder = ? ORDER BY user_key", folder);
    while (rows.Next()) {
        rights.push_back({rows.Text(0), rows.Int(1)});
    }
    return rights;
}

void Vault::SetRightsOfFolder(const User& by, Id folder, const std::vector<FolderRight>& rights) {
    Need(by, Role::Administrator);
    if (folder == 0) {
        throw VaultError("The roles of the users hold for the whole vault. Choose a folder in it.");
    }
    impl_->NeedFolder(folder);
    Transaction all(impl_->db);
    impl_->db.Run("DELETE FROM folder_rights WHERE folder = ?", folder);
    std::string text;
    for (const auto& [user, role] : rights) {
        if (role < kNoAccess || role > static_cast<int>(Role::Approver)) {
            throw VaultError("There is no such role for a folder.");
        }
        if (!user.empty() && !impl_->db.Query("SELECT 1 FROM users WHERE key = ?", KeyOf(user)).Next()) {
            throw VaultError("There is no user with the name " + user + ".");
        }
        impl_->db.Run("INSERT OR REPLACE INTO folder_rights (folder, user_key, user, role) VALUES (?, ?, ?, ?)", folder, KeyOf(user), user, static_cast<Id>(role));
        text += (text.empty() ? "" : ", ") + (user.empty() ? "everyone else" : user) + " " + (role == kNoAccess ? "no access" : NameOf(static_cast<Role>(role)));
    }
    impl_->Log(0, by, "Changed the rights for a folder", impl_->FolderPath(folder) + ": " + (text.empty() ? "as in the whole vault" : text));
    all.Commit();
}

Role Vault::HighestRole(const User& user) const {
    if (user.role >= Role::Approver) {
        return user.role;
    }
    auto row = impl_->db.Query("SELECT COALESCE(MAX(role), -1) FROM folder_rights WHERE user_key = ? OR user_key = ''", KeyOf(user.name));
    row.Next();
    return std::max(user.role, static_cast<Role>(std::clamp(row.Int(0), 0, static_cast<int>(Role::Approver))));
}

FolderRoles Vault::RolesOf(const User& user) const { return {impl_->db, user}; }

std::vector<Id> Vault::FoldersOf(VaultPart part, const std::vector<Id>& ids) const {
    const char* question = "";
    switch (part) {
    case VaultPart::File: question = "SELECT folder FROM files WHERE id = ?"; break;
    case VaultPart::Order: question = "SELECT DISTINCT f.folder FROM order_files i JOIN files f ON f.id = i.file WHERE i.change_order = ?"; break;
    case VaultPart::Branch: question = "SELECT folder FROM branches WHERE id = ?"; break;
    case VaultPart::Note: question = "SELECT f.folder FROM notes n JOIN versions v ON v.id = n.version JOIN files f ON f.id = v.file WHERE n.id = ?"; break;
    }
    std::set<Id> folders;
    for (const Id id : ids) {
        for (auto rows = impl_->db.Query(question, id); rows.Next();) {
            folders.insert(rows.Number(0));
        }
    }
    return {folders.begin(), folders.end()};
}

Id Vault::FolderAt(const std::string& path) const {
    auto parts = PathParts(path);
    parts.pop_back(); // The name of the file
    Id folder = 0;
    for (const auto& part : parts) {
        const auto next = impl_->FindFolder(folder, part);
        if (!next) {
            break;
        }
        folder = *next;
    }
    return folder;
}

FolderRoles::FolderRoles(Database& db, const Vault::User& user) : user_(user) {
    if (user.role == Role::Administrator) {
        return;
    }
    const std::string key = KeyOf(user.name);
    for (auto rows = db.Query("SELECT folder, user_key, role FROM folder_rights WHERE user_key = ? OR user_key = '' ORDER BY user_key", key); rows.Next();) {
        set_[rows.Number(0)] = rows.Int(2); // The user's own comes after that of everyone else.
    }
    isNeeded_ = !set_.empty();
    if (!isNeeded_) {
        return;
    }
    for (auto rows = db.Query("SELECT id, parent FROM folders"); rows.Next();) {
        parents_[rows.Number(0)] = rows.Number(1);
    }
    for (auto rows = db.Query("SELECT DISTINCT b.folder, f.folder FROM branches b JOIN branch_files i ON i.branch = b.id JOIN files f ON f.id = i.origin"); rows.Next();) {
        origins_[rows.Number(0)].push_back(rows.Number(1));
    }
}

int FolderRoles::In(Id folder) const {
    if (!isNeeded_) {
        return static_cast<int>(user_.role);
    }
    const auto known = known_.find(folder);
    if (known != known_.end()) {
        return known->second;
    }
    int role = static_cast<int>(user_.role);
    if (const auto own = set_.find(folder); own != set_.end()) {
        role = own->second;
    } else if (const auto branch = origins_.find(folder); branch != origins_.end()) {
        bool isHidden = false; // Copies must not show what their main files hide.
        role = kNoAccess;
        for (const Id origin : branch->second) {
            role = std::max(role, In(origin));
            isHidden = isHidden || In(origin) == kNoAccess;
        }
        role = isHidden ? kNoAccess : role;
    } else if (const auto parent = parents_.find(folder); parent != parents_.end()) {
        role = In(parent->second);
    }
    known_[folder] = role;
    return role;
}

} // namespace spark3d::services::pdm
