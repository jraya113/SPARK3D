#pragma once

#include "spark3d/package/documents.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// What saved documents of every kind say about other files. It can be read and changed without building anything.
namespace spark3d::document {

struct DocumentText {
    package::Kind kind = package::Kind::Part;
    nlohmann::json content;
    int version = 0;
    bool isAlone = false; // The oldest documents are the text without a package.
};

[[nodiscard]] std::string_view MainEntry(package::Kind kind);
/// The name with its ending, and without it
[[nodiscard]] std::string NameOf(const std::filesystem::path& path);
[[nodiscard]] std::string StemOf(const std::string& file);

/// Throws std::runtime_error when it cannot be read.
[[nodiscard]] DocumentText ReadText(const std::string& file);
[[nodiscard]] package::Entry EntryOf(const DocumentText& text);

/// Gives `change` every name of another file in the document, and takes the new name from it.
void ChangeLinks(DocumentText& text, const std::function<std::string(const std::string&)>& change);
/// The links as whole paths. Point clouds are files of other programs, which always stay outside.
[[nodiscard]] std::vector<std::string> LinksOf(DocumentText text, const std::string& file);
/// Those of the links that the document has a copy of, see linked_copies.hpp
[[nodiscard]] std::vector<std::string> CopiedLinksOf(const DocumentText& text, const std::string& file);
/// The document is read from `from` and will be in `to`.
void ChangePointClouds(DocumentText& text, const std::string& from, const std::filesystem::path& to);

} // namespace spark3d::document
