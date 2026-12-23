#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/kernel/face_pattern.hpp"
#include "spark3d/meshedit/lattice.hpp"

namespace spark3d::document {

/// What the parameters of a Lattice say.
[[nodiscard]] kernel::Result<meshedit::Lattice> LatticeOf(const FeatureNode& f);

/// What the parameters of a FacePattern say.
[[nodiscard]] kernel::Result<kernel::FacePattern> FacePatternOf(const FeatureNode& f);

} // namespace spark3d::document
