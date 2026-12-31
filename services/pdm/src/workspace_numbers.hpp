#pragma once

#include "spark3d/services/pdm/vault_client.hpp"

#include <filesystem>
#include <string>
#include <vector>

/// Part numbers for files on their way into the vault.
namespace spark3d::services::pdm {

struct FileToNumber {
    std::filesystem::path path;
    CommitItem* item = nullptr;
    std::string known;   // The number that the vault has for this file
    bool mayWrite = true; // False for a file that is open with changes that are not saved
};
/// Gives a number to each part and assembly in these files that has none, when the vault gives numbers. A new file that
/// is a copy of a numbered one gets a number of its own. The number is written into the file, and `item` follows. A file
/// that cannot be written has the number only in the vault. Returns the files that were written.
std::vector<std::filesystem::path> GiveNumbers(VaultClient& client, const std::vector<FileToNumber>& files);

/// Whether `outside` is the file `inside` the vault from before it got its numbers.
[[nodiscard]] bool IsSameWithoutNumbers(const std::filesystem::path& outside, const std::filesystem::path& inside,
                                        const std::filesystem::path& temporary);

} // namespace spark3d::services::pdm
