#pragma once

#include "spark3d/services/pdm/workspace.hpp"

#include <filesystem>
#include <memory>
#include <vector>

class QTemporaryDir;

namespace spark3d::ui::desktop {

/// A file and the ones that it is made of, copied to a folder that goes with this.
struct PdmCopies {
    std::shared_ptr<QTemporaryDir> folder;
    std::filesystem::path file;
};

/// `list` is that of VaultClient::FetchList for one file. Throws VaultError.
[[nodiscard]] PdmCopies CopyAside(services::pdm::Workspace& files, const std::vector<services::pdm::FetchItem>& list);

/// Lets each assembly in the folder of a vault use its parts as they are there. The vault looks after their versions, so
/// copies that the assembly brought along from before are of no use.
void TakeVaultPartsFromFiles();

} // namespace spark3d::ui::desktop
