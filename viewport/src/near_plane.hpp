#pragma once

class vtkRenderer;

namespace spark3d::viewport {

/// Moves the near plane of a perspective view as close to what it shows as is safe. VTK leaves it right
/// at the camera when a body reaches past the side of the camera, although nothing is there to be seen.
/// Hardly any depth is left for the model then, and the lines behind a face shine through it.
void RaiseNearPlane(vtkRenderer* renderer);

} // namespace spark3d::viewport
