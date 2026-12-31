#pragma once

#include "database.hpp"
#include "spark3d/services/pdm/folder_rights.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <map>
#include <vector>

namespace spark3d::services::pdm {

/// What one user may do in each folder, as the vault is now.
class FolderRoles {
public:
    FolderRoles(Database& db, const Vault::User& user);
    /// Whether any folder is different from the whole vault. Never for administrators.
    [[nodiscard]] bool IsNeeded() const { return isNeeded_; }
    /// A Role, or kNoAccess.
    [[nodiscard]] int In(Id folder) const;

private:
    Vault::User user_;
    bool isNeeded_ = false;
    std::map<Id, int> set_;                  // For this user or everyone
    std::map<Id, Id> parents_;
    std::map<Id, std::vector<Id>> origins_;  // The folders of the main files, by the folder of a branch
    mutable std::map<Id, int> known_;
};

} // namespace spark3d::services::pdm
