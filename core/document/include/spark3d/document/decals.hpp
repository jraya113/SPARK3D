#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/kernel/decal_place.hpp"

#include <memory>
#include <string>
#include <vector>

namespace spark3d::document {

class ICommandSession;

/// A picture on faces of a body.
struct Decal {
    std::string featureId; // Empty on a placed part
    std::shared_ptr<const PictureFile> picture;
    kernel::DecalPlace place{};
    double opacity = 1.0;
    std::string bodyId;
    std::vector<int> faces; // By index in the body
};

/// The pictures on all bodies in the order of the history, those of placed parts included. A later one
/// covers an earlier one. They follow their faces when those move, change or are divided.
[[nodiscard]] std::vector<Decal> DecalsOf(const ICommandSession& session);

/// The one that this feature makes, also while it is not in the document yet. Without faces when it has
/// none, or when the picture is missing.
[[nodiscard]] Decal DecalOf(const ICommandSession& session, const FeatureNode& f);

} // namespace spark3d::document
