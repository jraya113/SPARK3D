#pragma once

#include <nlohmann/json_fwd.hpp>

#include <span>
#include <string>

// Brings the JSON of an older file to the form of the present version, one version after the other.
namespace spark3d::document {

struct SchemaMigration {
    int fromVersion = 0;
    int toVersion = 0;
    void (*migrate)(nlohmann::json&) = nullptr;
};

/// The steps for document.json, from version 1 up to kDocumentFileVersion
[[nodiscard]] std::span<const SchemaMigration> DocumentMigrations();

/// Takes the steps from the `version` in the file up to `newest`. Gives what is wrong, or nothing. `what` names the file
/// in it, such as "document". Throws the exceptions of the JSON library for a file that is damaged.
[[nodiscard]] std::string Migrate(nlohmann::json& file, std::span<const SchemaMigration> steps, int newest, const std::string& what);

} // namespace spark3d::document
