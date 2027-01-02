// What a size goes from and to, by the faces and edges that it is on.
#pragma once

#include "spark3d/drawing/model_annotations.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <optional>
#include <vector>

namespace spark3d::mbd {

/// One place for a round size, two for the others. Empty when the faces and edges do not have such a size.
[[nodiscard]] std::vector<drawing::ModelPlace> PlacesOf(const Annotation& annotation, SizeKind kind, const PartFeatures& part);
[[nodiscard]] std::optional<double> DistanceBetween(const drawing::ModelPlace& a, const drawing::ModelPlace& b);
/// Between 0 and 180 degrees, before the place of the text decides which of the angles is meant.
[[nodiscard]] std::optional<double> AngleBetween(const drawing::ModelPlace& a, const drawing::ModelPlace& b);

} // namespace spark3d::mbd
