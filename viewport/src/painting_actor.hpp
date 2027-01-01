#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>

class vtkActor;

namespace spark3d::viewport {

/// Colors on the surface of a body, or stripes and surroundings that it mirrors. Null for a painting that cannot be drawn.
[[nodiscard]] vtkSmartPointer<vtkActor> MakePainting(const Painting& painting);

} // namespace spark3d::viewport
