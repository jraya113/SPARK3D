#pragma once

#include "spark3d/kernel/mold_slides.hpp"

#include <vector>

namespace spark3d::kernel {

/// Several copies of a part in one mold, in columns and rows. The first copy is where the part is. For a
/// pull along Z the columns follow each other along X and the rows along Y, for X along Y and Z, and for Y
/// along X and Z.
struct CavityLayout {
    int columns = 1;
    int rows = 1;
    double columnGap = 20.0; // Between two parts, in mm
    double rowGap = 20.0;
    bool turned = false; // Every second column is turned by half a turn around `pull`
};

inline constexpr int kMostCavities = 64;

struct CavityMold {
    SlideMold mold;    // The slides of the first copy come first
    Shape parts;       // All copies, with the shrinkage
    int cavities = 1;
};

/// SplitMoldWithSlides for all copies of the part, in one block. More than one needs a pull along an axis
/// of the model and a flat parting line.
[[nodiscard]] Result<CavityMold> SplitMoldForMany(const Shape& part, const MoldSpec& spec, const SlideSpec& slides,
                                                  const CavityLayout& layout);

} // namespace spark3d::kernel
