#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The ZIP file that a saved document is. FILE_FORMAT.md in this module describes what is inside.
namespace spark3d::package {

/// The document itself, as JSON text.
inline constexpr std::string_view kDocumentEntry = "document.json";
/// The text of a presentation, in place of kDocumentEntry.
inline constexpr std::string_view kPresentationEntry = "presentation.json";
/// The text of a drawing in a file of its own, in place of kDocumentEntry.
inline constexpr std::string_view kDrawingEntry = "drawing.json";
/// What the finished bodies are. Their shapes are beside it.
inline constexpr std::string_view kShapesEntry = "shapes/shapes.json";

struct Entry {
    std::string name; // ASCII, with "/" between folders
    std::string data;
};

/// A ZIP file with these entries. It holds no date, so the same entries always give the same bytes.
/// Empty when the entries are too large for a ZIP file, which is 4 GB.
[[nodiscard]] std::optional<std::string> Write(std::span<const Entry> entries);

/// True when the bytes start like a ZIP file.
[[nodiscard]] bool IsPackage(std::string_view bytes);

/// Reads the entries of a ZIP file. The bytes must outlive it.
class Reader {
public:
    /// Empty when the bytes are not a whole ZIP file, for example because the end is missing.
    [[nodiscard]] static std::optional<Reader> Open(std::string_view bytes);

    [[nodiscard]] bool Has(std::string_view name) const;
    /// How many bytes all entries say they have when unpacked. Other libraries set that much memory aside.
    [[nodiscard]] std::uint64_t UnpackedSize() const;
    /// Empty when there is no such entry or when it is damaged.
    [[nodiscard]] std::optional<std::string> Read(std::string_view name) const;

private:
    struct Item {
        std::string name;
        int method = 0;
        std::uint32_t crc = 0;
        std::size_t size = 0;
        std::string_view packed;
    };
    [[nodiscard]] const Item* Find(std::string_view name) const;

    std::vector<Item> items_;
};

/// The JSON text of a document, out of a package or out of an older document that is the text itself.
/// Empty when it cannot be read, and then `error` says why.
[[nodiscard]] std::optional<std::string> DocumentText(std::string_view bytes, std::string& error);

/// Whether a JSON text has more lists inside each other than any file of SPARK3D, which would use up the
/// stack of whoever copies it. Also looks into texts, because those can be JSON again.
[[nodiscard]] bool IsTooDeep(std::string_view json);

} // namespace spark3d::package
