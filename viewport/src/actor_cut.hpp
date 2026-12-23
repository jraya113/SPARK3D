#pragma once

#include <vector>

class vtkActor;
class vtkPlane;

namespace spark3d::viewport {

/// Where the picture is cut open. A plane keeps the side that its normal points to.
struct Cut {
    std::vector<vtkPlane*> planes; // None: nothing is cut away
    /// With two planes: true keeps what lies on the right side of either plane, false only what lies on
    /// the right side of both.
    bool either = false;
};

void CutActor(vtkActor* actor, const Cut& cut);
/// Draws only what lies on the side of the plane that its normal points to. Without a plane, all of it.
void CutActor(vtkActor* actor, vtkPlane* plane);

} // namespace spark3d::viewport
