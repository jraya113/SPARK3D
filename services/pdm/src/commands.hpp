#pragma once

#include "spark3d/services/pdm/vault.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>

namespace spark3d::services::pdm {

/// Runs a command that only needs the vault, for a server or a vault in a cloud storage. Nothing when it is not one of
/// these. Throws VaultError when the vault refuses it.
[[nodiscard]] std::optional<nlohmann::json> RunCommand(Vault& vault, const Vault::User& user, const std::string& command,
                                                       const nlohmann::json& request);

/// Whether the command changes what all users see. A vault in a cloud storage writes these into its history, and every
/// device repeats them, so what they do must stay the same in later versions of SPARK3D.
[[nodiscard]] bool IsChange(const std::string& command);
/// The rules that a change needs, see kRules. As old as possible, so that older versions of SPARK3D can follow a vault in
/// a cloud storage until someone uses what they do not know.
[[nodiscard]] int RulesFor(const Vault& vault, const std::string& command, const nlohmann::json& request);

} // namespace spark3d::services::pdm
