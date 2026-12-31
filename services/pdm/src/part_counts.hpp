#pragma once

#include <nlohmann/json_fwd.hpp>

#include <map>
#include <optional>
#include <string>

namespace spark3d::services::pdm {

/// How often the text of a SPARK3D document places each file or standard part, with the copies of patterns and mirrors.
/// Suppressed ones do not count, except those that are only not loaded.
[[nodiscard]] std::map<std::string, int> CountParts(const nlohmann::json& document);

/// The path of a file that `model` names, both in the vault. Nothing when it lies outside.
[[nodiscard]] std::optional<std::string> PathFrom(const std::string& model, const std::string& use);
/// The other way: how `model` names the file at `path`, both in the vault.
[[nodiscard]] std::string LinkFrom(const std::string& model, const std::string& path);

} // namespace spark3d::services::pdm
