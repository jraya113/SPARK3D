#pragma once

#include "spark3d/services/pdm/vault.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// The folders that a command is about, 0 for the top. Nothing for one that is about the whole vault. What does not exist is
/// left out, because the vault says so itself.
[[nodiscard]] std::vector<Id> FoldersOfCommand(const Vault& vault, const std::string& command, const nlohmann::json& request);

/// RunCommand for a server, where users can have other roles in single folders than in the whole vault. Leaves out of the
/// answers what the user may not see.
[[nodiscard]] std::optional<nlohmann::json> RunWithRights(Vault& vault, const Vault::User& user, const std::string& command, const nlohmann::json& request);

} // namespace spark3d::services::pdm
