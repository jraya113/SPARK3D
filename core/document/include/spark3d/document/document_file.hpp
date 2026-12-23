#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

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

/// The name of a kind of feature in saved documents, such as "ExtrudeSketch".
[[nodiscard]] std::string FeatureTypeName(FeatureType type);
/// Every kind of feature.
[[nodiscard]] std::vector<FeatureType> FeatureTypes();

/// The contents of a sketch as JSON text.
[[nodiscard]] std::string SerializeSketch(const SketchData& sketch);
[[nodiscard]] kernel::Result<SketchData> ParseSketch(std::string_view text);

/// The points, faces and creases of a form, as they stand in the document file.
[[nodiscard]] std::string SerializeCage(const freeform::Cage& cage);
[[nodiscard]] kernel::Result<freeform::Cage> ParseCage(std::string_view text);

/// The connectors and wires of a cable harness. Reading fills in what is left out: connectors sit at the ends of
/// the route in their order, and those without a list of pins get the ones that wires go to.
[[nodiscard]] std::string SerializeHarness(const generators::HarnessPlan& plan);
[[nodiscard]] kernel::Result<generators::HarnessPlan> ParseHarness(std::string_view text);

/// The JSON text of a saved document, without reading the files of its parts. Takes the packed files
/// that SaveDocument writes and the plain ones of older versions.
[[nodiscard]] kernel::Result<std::string> ReadDocumentText(const std::filesystem::path& path);

/// Packs the JSON text and the finished bodies into one file, see core/package/FILE_FORMAT.md. Writes to
/// a temporary file first, so that a failure never damages an existing document.
[[nodiscard]] kernel::Result<bool> SaveDocument(
    const DocumentState& state, const std::filesystem::path& path);

/// Also reads the files of the components, from `library` when they are there already. A component
/// whose file cannot be read does not make this fail.
[[nodiscard]] kernel::Result<DocumentState> LoadDocument(
    const std::filesystem::path& path, ComponentLibrary* library = nullptr);

/// All finished bodies of a part as one shape. Reads this file alone, so it fails for an assembly and for
/// a part that needs another file to be built.
[[nodiscard]] kernel::Result<kernel::Shape> ReadPartShape(const std::filesystem::path& path);

} // namespace spark3d::document
