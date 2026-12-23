#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/drawing/model_annotations.hpp"

#include <vector>

namespace spark3d::mbd {

/// The sizes of the sketches that show theirs on the model, see document::BrowserNotes. They are only
/// there to look at, so their IDs are negative.
[[nodiscard]] std::vector<drawing::ModelAnnotation> SketchSizes(const document::ICommandSession& session);

/// The sizes that the part is made with, for its drawings: the dimensions of the sketches that features use, the
/// distances of extrusions, the sizes of boxes and cylinders, and the radii of fillets and holes. Parts of an
/// assembly have theirs in their own files.
[[nodiscard]] std::vector<drawing::ModelDimension> ModelDimensions(const document::ICommandSession& session);

/// Where the size with this ID comes from: a constraint of a sketch, or a parameter of a feature.
struct SizeOrigin {
    std::string feature;
    int constraint = 0; // 0 for a parameter
    std::string parameter{};
};
[[nodiscard]] SizeOrigin OriginOfSize(const std::string& id);

} // namespace spark3d::mbd
