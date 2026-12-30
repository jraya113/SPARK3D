#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

/// Lets the ducts, pipes and devices that are joined to the moved parts follow. `moved` is `building` after the parts have
/// moved. The runs keep their directions and their slopes: each one goes along sideways and gets longer or shorter.
Result<bool> FollowServices(const IfcDocument& building, IfcDocument& moved, const std::vector<std::string>& ids, const Vec3& by);

} // namespace spark3d::bim
