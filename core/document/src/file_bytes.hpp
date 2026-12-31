#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/package/documents.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

[[nodiscard]] kernel::Result<std::string> ReadBytes(const std::filesystem::path& path);

/// Saves the entries of one document, see package::SaveAt. `what` names it in a message, such as "document".
[[nodiscard]] kernel::Result<bool> SaveEntries(
    const std::filesystem::path& path, package::Kind kind, const std::vector<package::Entry>& entries, const std::string& what,
    std::vector<package::PackedEntry> packed = {});

/// The oldest documents are a text without a package. This makes one of the file, so that others fit beside the document.
/// Does nothing to a package. Gives what went wrong, or nothing.
[[nodiscard]] std::string NeedPackage(const std::filesystem::path& file);

/// A document whose main entry was read
struct OpenedFile {
    std::string text;
    std::optional<package::Reader> entries; // Not for the oldest documents, which are the text alone
};
/// `mainEntry` is the entry with the text, such as package::kDocumentEntry. Reads nothing else.
[[nodiscard]] kernel::Result<OpenedFile> OpenEntries(const std::filesystem::path& path, std::string_view mainEntry, const std::string& what);

/// The way another file is named inside of `document`: from its folder, so that both can move together. A document in the
/// same file is named by "#" and its place, such as "#parts/Shaft", so that the file can get another name.
[[nodiscard]] std::string NameFrom(const std::filesystem::path& document, const std::string& file);

} // namespace spark3d::document
