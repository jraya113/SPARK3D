#pragma once

#include <array>

class vtkRenderer;

namespace spark3d::viewport {

/// Moves the near plane of a perspective view as close to what it shows as is safe. VTK leaves it right
/// at the camera when a body reaches past the side of the camera, although nothing is there to be seen.
/// Hardly any depth is left for the model then, and the lines behind a face shine through it.
void RaiseNearPlane(vtkRenderer* renderer);

/// Lets the camera see the floor as well, which reaches beyond the model. It takes no more depth than
/// needed, because lines behind a face shine through when there is a lot of it.
/// `floor` is the box around it.
void MakeRoomForGround(vtkRenderer* renderer, const std::array<double, 6>& floor);

} // namespace spark3d::viewport
