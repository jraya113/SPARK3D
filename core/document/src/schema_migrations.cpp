#include "schema_migrations.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace spark3d::document {

namespace {

using nlohmann::json;

/// Version 1 counted the offsets of a feature on a face from the center of the area that earlier holes had left. The
/// sign keeps the feature where that version put it.
void KeepPlacesFromAreas(json& document) {
    const auto types = FeatureTypes();
    for (auto& feature : document.at("features")) {
        const auto name = feature.at("type").get<std::string>();
        const bool hasOffset = std::ranges::any_of(
            types, [&](FeatureType type) { return FeatureTypeName(type) == name && IsKnownParameter(type, param::kOffsetU); });
        if (hasOffset && !feature.at("targetFace").get_ref<const std::string&>().empty()) {
            feature["placedFromArea"] = true;
        }
    }
}

/// Version 3 can have JSON where version 2 had texts with JSON, and links to documents in the same file. Older versions
/// understand neither. What version 2 wrote is right in version 3 as well.
void KeepAsItIs(json&) {}

constexpr std::array kDocumentSteps{SchemaMigration{1, 2, &KeepPlacesFromAreas}, SchemaMigration{2, 3, &KeepAsItIs}};
static_assert(kDocumentSteps.back().toVersion == kDocumentFileVersion, "The newest version needs a step that leads to it");

} // namespace

std::span<const SchemaMigration> DocumentMigrations() {
    return kDocumentSteps;
}

std::string Migrate(json& file, std::span<const SchemaMigration> steps, int newest, const std::string& what) {
    int version = package::WholeNumber(file.at("version"));
    if (version > newest) {
        return "This " + what + " was saved by a newer version of Spark Designer";
    }
    while (version < newest) {
        const auto step = std::ranges::find(steps, version, &SchemaMigration::fromVersion);
        if (step == steps.end() || step->toVersion <= version) {
            return "This " + what + " has an unknown version";
        }
        step->migrate(file);
        version = step->toVersion;
        file["version"] = version;
    }
    return {};
}

} // namespace spark3d::document
