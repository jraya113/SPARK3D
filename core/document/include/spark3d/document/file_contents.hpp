#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/package/documents.hpp"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Works on the documents of a saved file as a whole: which ones there are, and copies of them with everything they
// use. Files are named as in FeatureNode::componentFile, also those inside of a file, see package::AddressOf.
namespace spark3d::document {

struct ContainedDocument {
    std::string file;   // Its address
    std::string inside; // As in package::Place. Empty for the main document
    std::string name;
    package::Kind kind = package::Kind::Part;
    std::vector<std::string> usedBy; // Addresses of the documents of this file that need it
    std::vector<std::string> links;  // What it uses from other files
    std::vector<std::string> copied; // Those of `links` that the file has a copy of, so that it opens without them
};
/// The main document comes first. Fails when the file cannot be read.
[[nodiscard]] kernel::Result<std::vector<ContainedDocument>> ListContents(const std::string& file);

struct CopiedDocuments {
    std::map<std::string, std::string> places; // Where each document was, and where its copy is
    std::vector<std::string> missing;          // Files that a document names, but that are not there
};
/// Says of a file that a copied document uses whether it is copied too.
using TakesAlong = std::function<bool(const std::string& file)>;

/// Copies these documents into a file that is there, with what they use from their own files, and also what `takes`
/// wants. A document that is there already with the same content is used again. All others get a free name.
[[nodiscard]] kernel::Result<CopiedDocuments> CopyInto(const std::string& file, const std::vector<std::string>& documents, const TakesAlong& takes = {});

/// Makes a document the main one of a new file, with everything it uses as in CopyInto. Replaces a file at that place.
[[nodiscard]] kernel::Result<CopiedDocuments> CopyOut(const std::string& document, const std::string& file, const TakesAlong& takes = {});

/// As CopyOut, but the document leaves its file, and the others there use the new file from then on.
[[nodiscard]] kernel::Result<CopiedDocuments> MoveOut(const std::string& document, const std::string& file);

/// Takes files that the documents of a file use into this file, and links them to these copies. All of them without `takes`.
/// `places` stays empty when there was nothing to take.
[[nodiscard]] kernel::Result<CopiedDocuments> PackLinks(const std::string& file, const TakesAlong& takes = {});

/// Copies a file with all its documents, which still find the other files that they use. Replaces a file at that place.
[[nodiscard]] kernel::Result<bool> CopyFile(const std::string& from, const std::string& to);

/// Gives a document inside of a file another name. The others still find it. The result is the new address.
[[nodiscard]] kernel::Result<std::string> RenameInFile(const std::string& document, std::string_view name);

/// Why a document cannot be taken out of its file, for example because another one there uses it.
[[nodiscard]] kernel::Result<bool> CanRemoveFromFile(const std::string& document);
/// Takes a document out of its file. Refuses while another one there uses it.
[[nodiscard]] kernel::Result<bool> RemoveFromFile(const std::string& document);

/// Takes everything but the main document out of a file, also what is in use.
[[nodiscard]] kernel::Result<bool> KeepOnlyMain(const std::string& file);

} // namespace spark3d::document
