#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The version that this program writes. Raise it when an older program could misread a new file.
inline constexpr int kDocumentFileVersion = 1;

/// Extension of SPARK3D documents, with the dot.
inline constexpr std::string_view kDocumentFileExtension = ".spark3d";

/// Writes the state as JSON text.
[[nodiscard]] kernel::Result<std::string> SerializeDocument(const DocumentState& state);

/// Fails on text that is not a SPARK3D document, on a newer version and on incomplete content.
[[nodiscard]] kernel::Result<DocumentState> ParseDocument(std::string_view text);

/// The name of a kind of feature in saved documents, such as "ExtrudeSketch".
[[nodiscard]] std::string FeatureTypeName(FeatureType type);
/// Every kind of feature.
[[nodiscard]] std::vector<FeatureType> FeatureTypes();

/// The contents of a sketch as JSON text.
[[nodiscard]] std::string SerializeSketch(const SketchData& sketch);
[[nodiscard]] kernel::Result<SketchData> ParseSketch(std::string_view text);

/// Writes to a temporary file first, so that a failure never damages an existing document.
[[nodiscard]] kernel::Result<bool> SaveDocument(
    const DocumentState& state, const std::filesystem::path& path);

[[nodiscard]] kernel::Result<DocumentState> LoadDocument(const std::filesystem::path& path);

} // namespace spark3d::document
