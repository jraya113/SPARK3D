#pragma once

#include "spark3d/package/manifest.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/safe_file.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A SPARK3D file can hold several documents: the main one, and others in folders of the ZIP file. Each of them has an
// address that looks like a path, so that everything that takes the path of a document also takes one inside of a file:
//
//     /work/Pump.SPARK                    the main document
//     /work/Pump.SPARK/parts/Shaft.SPARK  the part "Shaft" in the same file, whose entries are in parts/Shaft/
namespace spark3d::package {

inline constexpr std::string_view kPartsFolder = "parts"; // Assemblies as well
inline constexpr std::string_view kDrawingsFolder = "drawings";
inline constexpr std::string_view kPresentationsFolder = "presentations";

/// The folder for further documents of this kind
[[nodiscard]] std::string_view FolderFor(Kind kind);

/// Where a document is
struct Place {
    std::filesystem::path file;
    std::string inside; // Such as "parts/Shaft". Empty for the main document

    [[nodiscard]] bool IsMain() const { return inside.empty(); }
    friend bool operator==(const Place&, const Place&) = default;
};

[[nodiscard]] Place PlaceOf(const std::filesystem::path& address);
[[nodiscard]] std::filesystem::path AddressOf(const Place& place);
/// The file on the disk that holds the document
[[nodiscard]] std::filesystem::path FileOf(const std::filesystem::path& address);
/// The folder on the disk with that file
[[nodiscard]] std::filesystem::path HomeOf(const std::filesystem::path& address);

/// Whether the document is there. Any other file on the disk counts as well.
[[nodiscard]] bool IsThere(const std::filesystem::path& address);

/// Stands for the content of a document. It changes when the document does, but not when another document of
/// the same file does, or when the same content is saved again. Empty when there is no such document.
[[nodiscard]] std::optional<std::uint64_t> StampOf(const std::filesystem::path& address);

/// What a document is. Empty when there is none, and for the text of an old document.
[[nodiscard]] std::optional<Kind> KindAt(const std::filesystem::path& address);

/// Opens the file and shows only the entries of this document, by their usual names.
[[nodiscard]] std::optional<Reader> OpenAt(const std::filesystem::path& address, std::string* problem = nullptr);

struct DocumentInFile {
    std::string inside; // As in Place
    std::string name;   // Without a folder. Empty for the main document, which has the name of the file
    Kind kind = Kind::Part;
};
/// The entries of one document that `isWanted` takes, in the order of their names and without unpacking them. Empty when the
/// document is there and cannot be read, and then `problem` says why.
[[nodiscard]] std::optional<std::vector<PackedEntry>> EntriesAt(
    const std::filesystem::path& address, const std::function<bool(std::string_view name)>& isWanted, std::string& problem);

/// The main document comes first, and the others in the order of their names. None for a file that is no package.
[[nodiscard]] std::vector<DocumentInFile> DocumentsIn(const std::filesystem::path& file);
/// `whole` is the reader of a whole file, not of a folder in it.
[[nodiscard]] std::vector<DocumentInFile> DocumentsIn(const Reader& whole);

/// Makes a text fit to be the name of a document in a file: without signs that Windows does not allow in names.
[[nodiscard]] std::string FitName(std::string_view wanted);

/// The documents of a file, to change which ones there are. Nothing is written before Save.
class Container {
public:
    /// Of a file that is there. Empty when it cannot be read, and then `problem` says why.
    [[nodiscard]] static std::optional<Container> Load(const std::filesystem::path& file, std::string& problem);

    [[nodiscard]] bool Has(std::string_view inside) const;
    [[nodiscard]] std::size_t Count() const { return documents_.size(); }
    [[nodiscard]] std::vector<DocumentInFile> Documents() const;
    /// The place for a new document. Capital and small letters count as the same, and a number makes the name free.
    [[nodiscard]] std::string FreePlace(Kind kind, std::string_view wanted) const;

    /// Puts the entries in the place of the document that was there.
    /// `packed` are more entries of the document, such as large ones that another file has already.
    [[nodiscard]] bool Put(const std::string& inside, Kind kind, const std::vector<Entry>& entries, std::vector<PackedEntry> packed = {});
    /// Takes a document of another file over as it is.
    [[nodiscard]] bool Copy(const Container& from, std::string_view theirs, const std::string& inside);
    /// The unpacked content of an entry. Empty when it is not there or damaged.
    [[nodiscard]] std::optional<std::string> Read(std::string_view inside, std::string_view entry) const;
    /// Puts one entry in the place of the one with the same name, or beside the others.
    [[nodiscard]] bool SetEntry(std::string_view inside, const Entry& entry);
    [[nodiscard]] std::vector<std::string> EntriesOf(std::string_view inside) const;
    void RemoveEntry(std::string_view inside, std::string_view entry);
    /// Nothing else may be at the new place. Links to the document stay as they are.
    void Move(std::string_view inside, const std::string& to);
    void Remove(std::string_view inside);

    /// The whole file. Empty without a main document, or when the memory is not enough.
    [[nodiscard]] std::optional<std::string> Bytes() const;
    /// Gives what went wrong, or nothing.
    [[nodiscard]] std::string Save(const std::filesystem::path& file, Backup backup = Backup::None) const;

private:
    struct Document {
        std::string inside;
        Kind kind = Kind::Part;
        std::vector<PackedEntry> entries; // By their names in the document
    };
    [[nodiscard]] const Document* Find(std::string_view inside) const;

    std::vector<Document> documents_;
};

/// Saves one document and leaves the others of its file as they are. A file with several documents gets a backup
/// when this program saves it for the first time. The revisions follow, see RaiseRevisions. Gives what went wrong, or nothing.
/// `packed` as in Container::Put.
[[nodiscard]] std::string SaveAt(
    const std::filesystem::path& address, Kind kind, const std::vector<Entry>& entries, std::vector<PackedEntry> packed = {});

} // namespace spark3d::package
