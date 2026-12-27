#pragma once

#include "spark3d/services/pdm/google_drive.hpp"
#include "spark3d/services/pdm/vault_client.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// A vault that lives in a Google Drive, without a server. Every device of the user keeps a copy of its lists.
///
/// The vault is a folder with files that never change: the contents of the files, and numbered entries. An entry holds
/// one change, such as a check-in, and the ID that the entry after it will have. A device that wants to change something
/// first reads all entries, and then makes the next one. When two devices do this at once, Google Drive accepts only one
/// file with this ID, and the other device reads the new entry and looks again whether its change still fits.
/// `FORMAT_GOOGLE_DRIVE.md` describes the files.
class DriveVault final : public VaultChannel {
public:
    struct Found {
        std::string id; // Of the folder in Google Drive
        std::string name;
        std::string created; // As Google Drive writes it
        std::string first;   // The ID of the first entry
    };

    /// The vaults in this Google Drive.
    [[nodiscard]] static std::vector<Found> List(GoogleDrive& drive);
    /// Makes an empty vault. Throws VaultError.
    static Found Make(GoogleDrive& drive, const std::string& name);

    /// `copies` is a folder of this device for the lists of all vaults. They can be made again at any time.
    DriveVault(std::unique_ptr<GoogleDrive> drive, Found vault, std::filesystem::path copies, std::string computer);
    ~DriveVault() override;

    nlohmann::json Call(const std::string& command, const nlohmann::json& request) override;
    void Upload(const std::filesystem::path& file, const std::string& hash, const Progress& progress) override;
    void Download(const std::string& hash, const std::filesystem::path& file, const Progress& progress) override;
    void SetCancelled(bool cancelled) noexcept override;

private:
    struct Entry;
    struct Copy;

    void OpenCopy(bool fresh);
    /// Reads what other devices did.
    void Follow();
    void FollowWhatIsThere();
    /// Reads the answer of the vault to a change, and writes the change into Google Drive.
    nlohmann::json Change(const std::string& command, const nlohmann::json& request);
    /// Deletes files with contents that no entry names. The entry about it comes first, so that no device names them later.
    nlohmann::json CleanUp();
    /// Does what the entry says in the copy. Only counts when the caller commits it.
    nlohmann::json Apply(const Entry& entry);

    std::unique_ptr<GoogleDrive> drive_;
    Found vault_;
    std::filesystem::path copies_;
    std::string computer_;
    std::string user_;
    std::unique_ptr<Copy> copy_;
};

} // namespace spark3d::services::pdm
