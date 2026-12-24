// Stands in for ransac.cpp in a build without CGAL.
#include "ransac.hpp"

namespace spark3d::scan {

bool CanFindRegions() {
    return false;
}

std::vector<FoundShape> SearchShapes(const std::vector<Sample>&, const SearchOptions&, const Progress&) {
    return {};
}

} // namespace spark3d::scan
