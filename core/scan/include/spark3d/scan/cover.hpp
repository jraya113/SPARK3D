#pragma once

#include "spark3d/kernel/solid_on_mesh.hpp"
#include "spark3d/scan/regions.hpp"

#include <vector>

namespace spark3d::scan {

/// Which surface follows each triangle of a scan.
struct Covering {
  std::vector<int> of; // By triangle: the place in `covers`, or -1 where
                       // nothing smooth follows the scan closely enough
  std::vector<kernel::MeshCover> covers;
};

} // namespace spark3d::scan
