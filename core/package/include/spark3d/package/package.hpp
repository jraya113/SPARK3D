#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The ZIP file that a saved document is. FILE_FORMAT.md in this module describes what is inside.
namespace spark3d::package {

struct Manifest;

/// The document itself, as JSON text.
inline constexpr std::string_view kDocumentEntry = "document.json";
/// The text of a presentation, in place of kDocumentEntry.
inline constexpr std::string_view kPresentationEntry = "presentation.json";
/// The folder beside kPresentationEntry with the pictures, videos and sounds of a presentation.
inline constexpr std::string_view kMediaFolder = "media/";
/// The text of a drawing in a file of its own, in place of kDocumentEntry.
inline constexpr std::string_view kDrawingEntry = "drawing.json";
/// What the finished bodies are. Their shapes are beside it.
inline constexpr std::string_view kShapesEntry = "shapes/shapes.json";

struct Entry {
    std::string name; // UTF-8, with "/" between folders
    std::string data;
    int schemaVersion = 0; // Of the JSON text in it, 0 for other entries
};

/// An entry as it is in the file. It can go into another file without unpacking it.
struct PackedEntry {
    std::string name;
    int method = 0;
    std::uint32_t crc = 0;
    std::uint64_t size = 0; // Unpacked
    std::string packed;
    std::string sha256;     // Empty when it is not known
    int schemaVersion = 0;
};

/// A ZIP file with these entries. It holds no date, so the same entries always give the same bytes.
/// SPARK3D's own files also get a manifest: WriteContainer in writer.hpp.
[[nodiscard]] std::optional<std::string> Write(std::span<const Entry> entries);

/// True when the bytes start like a ZIP file.
[[nodiscard]] bool IsPackage(std::string_view bytes);

/// Reads the entries of a ZIP file, one at a time. When the file has a manifest, each entry is compared with it.
class Reader {
public:
    /// Empty when the bytes are not a whole ZIP file, for example because the end is missing, or when a newer version
    /// of SPARK3D made it. `problem` then says why. The bytes must outlive the reader.
    [[nodiscard]] static std::optional<Reader> Open(std::string_view bytes, std::string* problem = nullptr);
    /// The same for a file on the disk. It reads only the list of the entries now, and each entry when it is asked for.
    /// The file does not stay open.
    [[nodiscard]] static std::optional<Reader> OpenFile(const std::filesystem::path& file, std::string* problem = nullptr);

    /// Null for a file without a manifest, or with a damaged one.
    [[nodiscard]] const Manifest* Listed() const;
    /// The same file, but with only the entries of a folder such as "parts/Shaft", by their names in there.
    [[nodiscard]] Reader In(std::string_view folder) const;
    [[nodiscard]] std::vector<std::string> Names() const;
    [[nodiscard]] bool Has(std::string_view name) const;
    /// How many bytes all entries say they have when unpacked. Other libraries set that much memory aside.
    [[nodiscard]] std::uint64_t UnpackedSize() const;
    /// Empty when there is no such entry or when it is damaged.
    [[nodiscard]] std::optional<std::string> Read(std::string_view name) const;
    /// The entry without unpacking it, to copy it into another file. Damage goes along and is found when it is read.
    [[nodiscard]] std::optional<PackedEntry> ReadPacked(std::string_view name) const;
    /// Stands for the content of an entry, from the list alone. Empty when there is no such entry.
    [[nodiscard]] std::string ContentMark(std::string_view name) const;

private:
    struct Archive;
    explicit Reader(std::shared_ptr<const Archive> archive) : archive_(std::move(archive)) {}
    [[nodiscard]] static std::optional<Reader> From(Archive archive, std::string* problem);

    [[nodiscard]] std::string Whole(std::string_view name) const { return folder_ + std::string(name); }

    std::shared_ptr<const Archive> archive_;
    std::string folder_; // With "/" at the end, or empty
};

/// The JSON text of a document, out of a package or out of an older document that is the text itself.
/// Empty when it cannot be read, and then `error` says why.
[[nodiscard]] std::optional<std::string> DocumentText(std::string_view bytes, std::string& error);

/// Whether a JSON text has more lists inside each other than any file of SPARK3D, which would use up the
/// stack of whoever copies it. Also looks into texts, because those can be JSON again.
[[nodiscard]] bool IsTooDeep(std::string_view json);

} // namespace spark3d::package
