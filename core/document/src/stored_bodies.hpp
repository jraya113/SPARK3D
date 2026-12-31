#pragma once

#include "body_record.hpp"
#include "spark3d/package/package.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// The finished bodies in a saved document. core/package/FILE_FORMAT.md describes them.
namespace spark3d::document {

/// The entries for the bodies. None when a body cannot be written, because a document without them
/// still opens, and none for bodies that were only imported. `history` stands for the features as they are in the document entry.
[[nodiscard]] std::vector<package::Entry> StoreBodies(const FinishedBodies& finished, const std::string& history);

/// The bodies of the document that was read into `state`. Null when there are none, when they belong to other features than `history` or when any of them is
/// damaged.
[[nodiscard]] std::shared_ptr<const FinishedBodies> ReadBodies(
    const package::Reader& file, const std::string& history, const DocumentState& state);

/// The entries for bodies that are only for showing the model, see FinishedBodies::displayOnly. `written` are the features
/// as they are in the document entry, with the names of other files that it has there. None when a part has changed since the
/// bodies were made from it. Saving the same document over its file `path` gives the same entries again.
[[nodiscard]] std::vector<package::Entry> StoreShownBodies(
    const FinishedBodies& finished, const std::string& history, const std::vector<FeatureNode>& written, const std::filesystem::path& path);

// For both kinds:

/// The name of the entry with the shape of a body. They count from 1.
[[nodiscard]] std::string ShapeEntry(std::size_t number);
/// What the list says about a body with a shape in `file`. `signatures` are those of the same shape in the file that it came
/// from, see SignaturesOf, or an empty object.
[[nodiscard]] nlohmann::json ItemOf(const BodyRecord& body, const std::string& file, const nlohmann::json& signatures);
/// The signatures of the faces and edges in such an item. Null for a list that lacks one.
[[nodiscard]] nlohmann::json SignaturesOf(const nlohmann::json& item);

} // namespace spark3d::document
