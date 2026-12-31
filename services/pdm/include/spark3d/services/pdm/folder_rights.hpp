#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <string>

/// What users may do in single folders of a vault on a server, and folders that were put away.
namespace spark3d::services::pdm {

/// The role of a user in a folder and all folders in it, in place of the one that they have in the whole vault. The
/// nearest folder counts. Administrators may do everything everywhere.
struct FolderRight {
    std::string user; // Empty for everyone who is not named for this folder
    int role = kNoAccess; // A Role up to Approver, or kNoAccess

    bool operator==(const FolderRight&) const = default;
};

/// A folder that nobody changes any more. Its files can be read, but searches leave them out.
struct ArchivedFolder {
    Id folder = 0;
    std::string path;
    std::string user;
    std::int64_t time = 0;
};

} // namespace spark3d::services::pdm
