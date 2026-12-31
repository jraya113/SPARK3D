#pragma once

#include "spark3d/services/pdm/vault_settings.hpp"

#include <QStringList>

#include <filesystem>
#include <functional>
#include <vector>

namespace spark3d::ui::desktop {

/// The files that a workshop needs of a released file, and what could not be made of it.
struct MadeFiles {
    std::vector<std::filesystem::path> files;
    QStringList problems;
};

/// Writes them to `folder`: of each drawing in the file a PDF file with all sheets and a DXF file for each sheet, and of each
/// part and assembly a STEP file. Their names end with the revision, which also goes into the title blocks that say none.
/// Files of other programs have none. Can run on any thread, takes long for large models, and stops early once `isStopped`.
[[nodiscard]] MadeFiles MakeReleaseFiles(const std::filesystem::path& file, const QString& revision, const services::pdm::ReleaseKinds& kinds,
                                         const std::filesystem::path& folder, const std::function<bool()>& isStopped);

} // namespace spark3d::ui::desktop
