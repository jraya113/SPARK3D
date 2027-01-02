#pragma once

#include "spark3d/mbd/characteristics.hpp"

#include <string>
#include <vector>

namespace spark3d::mbd {

/// The text of a QIF 3.0 file (ISO 23952) with the characteristics, the datums, and the faces that they are about, in mm and
/// degrees. Programs of measuring machines read it to plan an inspection. It has no shape: that is in a STEP file.
[[nodiscard]] std::string QifText(const std::vector<Characteristic>& characteristics, const AnnotationSet& set, const PartFeatures& part, const ProductData& product,
                                  const std::string& title);

} // namespace spark3d::mbd
