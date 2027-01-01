#include "pdm_copies.hpp"

#include "file_path.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/documents.hpp"

#include <QTemporaryDir>

namespace spark3d::ui::desktop {

std::vector<services::pdm::FetchItem> FetchVersion(services::pdm::VaultClient& client, services::pdm::Id file, int version) {
    const auto now = client.Files({file});
    const bool isLatest = !now.empty() && !now.front().deleted && now.front().version == version;
    return client.FetchList({file}, isLatest ? 0 : version);
}

PdmCopies CopyAside(services::pdm::Workspace& files, const std::vector<services::pdm::FetchItem>& list) {
    PdmCopies copies{std::make_shared<QTemporaryDir>(), {}};
    if (!copies.folder->isValid()) {
        throw services::pdm::VaultError("There is no place for temporary files. " + copies.folder->errorString().toStdString());
    }
    for (const auto& item : list) { // The file itself comes first.
        const auto copy = files.CopyTo(item, ToPath(copies.folder->path()));
        if (copies.file.empty()) {
            copies.file = copy;
        }
    }
    return copies;
}

void TakeVaultPartsFromFiles() {
    document::SetFilesQuestion([](const std::filesystem::path& document) { return services::pdm::Workspace::Find(package::FileOf(document)).has_value(); });
}

} // namespace spark3d::ui::desktop
