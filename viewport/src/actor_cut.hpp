#pragma once

class vtkActor;
class vtkPlane;

namespace spark3d::viewport {

/// Draws only what lies on the side of the plane that its normal points to. Without a plane, all of it.
void CutActor(vtkActor* actor, vtkPlane* plane);

} // namespace spark3d::viewport
