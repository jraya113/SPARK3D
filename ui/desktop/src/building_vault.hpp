#pragma once

#include "pdm_session.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

/// A shared building in the vault: an IFC file, of which everyone gets and stores versions. These run on the thread of the
/// vault and throw VaultError.
namespace spark3d::ui::desktop::building_vault {

using Id = services::pdm::Id;

struct Newest {
    int version = 0;
    bim::IfcDocument base;   // The version that this copy started from
    bim::IfcDocument theirs; // The newest one
};

/// The buildings that one can join
[[nodiscard]] std::vector<services::pdm::FileInfo> List(PdmSession::Access& access);
/// Puts the building into the vault as a new file at its top, and gives back what the vault says about it.
[[nodiscard]] services::pdm::FileInfo Add(PdmSession::Access& access, const std::string& name, const bim::IfcDocument& building);
/// With `base` 0, only the newest version.
[[nodiscard]] Newest Fetch(PdmSession::Access& access, Id file, int base);
/// Makes a new version, and gives back its number. 0 when someone else has made one since `newest`, and then nothing has changed.
[[nodiscard]] int Store(PdmSession::Access& access, Id file, int newest, const bim::IfcDocument& building, const std::string& comment);

} // namespace spark3d::ui::desktop::building_vault
