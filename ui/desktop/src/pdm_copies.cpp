#include "pdm_copies.hpp"

#include "file_path.hpp"

#include <QTemporaryDir>

namespace spark3d::ui::desktop {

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

} // namespace spark3d::ui::desktop
