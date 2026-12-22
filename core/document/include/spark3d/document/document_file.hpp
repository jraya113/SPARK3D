#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::document {

class ComponentLibrary;

/// The version that this program writes. Raise it when an older program could misread a new file.
inline constexpr int kDocumentFileVersion = 1;

/// Extension of SPARK3D documents, with the dot.
inline constexpr std::string_view kDocumentFileExtension = ".spark3d";

/// Writes the state as JSON text.
[[nodiscard]] kernel::Result<std::string> SerializeDocument(const DocumentState& state);

/// Fails on text that is not a SPARK3D document, on a newer version and on incomplete content.
[[nodiscard]] kernel::Result<DocumentState> ParseDocument(std::string_view text);

/// Writes to a temporary file first, so that a failure never damages an existing document.
[[nodiscard]] kernel::Result<bool> SaveDocument(
    const DocumentState& state, const std::filesystem::path& path);

/// Also reads the files of the components, from `library` when they are there already. A component
/// whose file cannot be read does not make this fail.
[[nodiscard]] kernel::Result<DocumentState> LoadDocument(
    const std::filesystem::path& path, ComponentLibrary* library = nullptr);

} // namespace spark3d::document
