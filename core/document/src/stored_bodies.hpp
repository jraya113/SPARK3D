#pragma once

#include "body_record.hpp"
#include "spark3d/package/package.hpp"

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

} // namespace spark3d::document
