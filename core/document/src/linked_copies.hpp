#pragma once

#include "spark3d/document/document_file.hpp"
#include "spark3d/package/package.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// A document can keep a copy of each part that it links from another file. It then stays as it was when that file changes
// or is missing, until the user takes over the new part.
namespace spark3d::document {

/// The entry with a copy, by the content that it has, see FeatureNode::componentContent
[[nodiscard]] std::string CopyEntry(const std::string& content);

/// Writes into each feature with a file of its own what that file is like, and gives the copies that belong into the saved
/// document at `path`.
[[nodiscard]] std::vector<package::Entry> NoteLinkedParts(std::vector<FeatureNode>& features, const std::filesystem::path& path, LinkedCopies copies);

/// Lets the features use their copy when the file is not the one that the document took over. `entries` are those of the
/// document at `path`. See also TakesPartsFromFiles.
void UseCopies(std::vector<FeatureNode>& features, const package::Reader& entries, const std::filesystem::path& path);

/// A file with only this document and what it needs, also copies of what it links. See file_contents.cpp.
[[nodiscard]] kernel::Result<std::string> PackAlone(const std::string& document);

} // namespace spark3d::document
