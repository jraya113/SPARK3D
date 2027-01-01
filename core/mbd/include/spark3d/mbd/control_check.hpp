#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <vector>

// Whether the annotations say enough about every face, so that the part can be made and measured without a drawing.
namespace spark3d::mbd {

enum class Control { Open,   // Nothing is written about the face.
                     Partly, // Its size, place, or direction is missing.
                     Fully };

struct FaceControl {
    Reference face;
    Control control = Control::Open;
    std::string missing; // What to add, as one sentence. Empty for Fully
};

/// Follows the sizes and tolerances from the datums to every face. A profile that goes all over holds all of them.
/// Exact sizes say nothing by themselves, and a general tolerance counts only for sizes that are written. Without a datum,
/// the face that most sizes start from takes its place.
[[nodiscard]] std::vector<FaceControl> CheckControl(const AnnotationSet& set, const PartFeatures& part);

} // namespace spark3d::mbd
