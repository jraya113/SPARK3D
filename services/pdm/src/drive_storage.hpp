#pragma once

#include "spark3d/services/pdm/google_drive.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// How the contents of a vault in Google Drive are. Google computes the hash of each file, so none has to be read.
struct DriveStorage {
    StorageReport report;
    std::vector<std::string> unused; // IDs of files that no entry names
};

/// `contents` are all files with contents in the folder of the vault, and `now` is in seconds since 1970.
[[nodiscard]] DriveStorage LookAtStorage(const Vault& lists, const std::vector<GoogleDrive::Item>& contents, std::int64_t now);

} // namespace spark3d::services::pdm
