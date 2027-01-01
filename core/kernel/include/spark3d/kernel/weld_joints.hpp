#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// A place where two parts can be welded.
struct WeldJoint {
    int firstFace = -1; // Beside the weld
    int secondFace = -1;
    bool isButt = false;   // The faces lie beside each other. Otherwise they form an inside corner
    bool isClosed = false; // Goes all the way around one of the parts
    double length = 0.0;
    double thickness = 0.0; // Of the thinner part, or 0 when that is not known
    double gap = 0.0;
};

/// Every place where two parts meet closely enough. Leaves out what is inside a tube, where nobody can weld, and
/// welds shorter than `least`.
[[nodiscard]] Result<std::vector<WeldJoint>> FindWeldJoints(const Shape& first, const Shape& second, double mostGap, double least);

} // namespace spark3d::kernel
