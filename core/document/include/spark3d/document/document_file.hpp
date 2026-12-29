#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/document/layup.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/package/manifest.hpp"

#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

class ComponentLibrary;

/// The version that this program writes. Raise it when an older program could misread a new file.
inline constexpr int kDocumentFileVersion = 3;

/// A property of a document that was started as an assembly, with the value "1".
inline constexpr const char* kAssemblyProperty = "assembly";

/// An assembly when it was started as one or has placed parts, otherwise a part.
[[nodiscard]] package::Kind KindOf(const DocumentState& state);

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

/// The layers of a composite part, as a list of {material, thickness, angle, boundary}.
[[nodiscard]] std::string SerializeLayup(const Layup& layup);
[[nodiscard]] kernel::Result<Layup> ParseLayup(std::string_view text);

/// The connectors and wires of a cable harness. Reading fills in what is left out: connectors sit at the ends of
/// the route in their order, and those without a list of pins get the ones that wires go to.
[[nodiscard]] std::string SerializeHarness(const generators::HarnessPlan& plan);
[[nodiscard]] kernel::Result<generators::HarnessPlan> ParseHarness(std::string_view text);

/// The JSON text of a saved document, without reading the files of its parts. Takes the packed files
/// that SaveDocument writes and the plain ones of older versions.
[[nodiscard]] kernel::Result<std::string> ReadDocumentText(const std::filesystem::path& path);

/// Whether a saved document keeps copies of the parts that it links from other files. With them, it stays as it is when
/// those files change or are missing.
enum class LinkedCopies {
    AsBefore, // When the file at that place has some
    Keep,
    None
};

/// Packs the JSON text and the finished bodies into one file, see core/package/FILE_FORMAT.md. Writes to
/// a temporary file first, so that a failure never damages an existing document.
[[nodiscard]] kernel::Result<bool> SaveDocument(
    const DocumentState& state, const std::filesystem::path& path, LinkedCopies copies = LinkedCopies::AsBefore);

/// Also reads the files of the components, from `library` when they are there already. A component
/// whose file cannot be read does not make this fail. Components that were not loaded when the document
/// was saved are loaded now.
[[nodiscard]] kernel::Result<DocumentState> LoadDocument(
    const std::filesystem::path& path, ComponentLibrary* library = nullptr);

/// All finished bodies of a part as one shape. Reads this file alone, so it fails for an assembly and for
/// a part that needs another file to be built.
[[nodiscard]] kernel::Result<kernel::Shape> ReadPartShape(const std::filesystem::path& path);
/// The same, but without reading the files of the components. LeaveOutParts has to follow.
[[nodiscard]] kernel::Result<DocumentState> LoadDocumentWithoutParts(const std::filesystem::path& path, ComponentLibrary& library);
/// Opens only a part of an assembly: these components are not loaded, and all others are. One that is
/// suppressed for another reason stays as it is.
void LeaveOutParts(DocumentState& state, const std::set<std::string>& featureIds, ComponentLibrary& library);

} // namespace spark3d::document
