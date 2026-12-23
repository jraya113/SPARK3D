#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>
#include <vtkType.h>

#include <functional>

class vtkActor;
class vtkPolyData;

namespace spark3d::viewport {

/// Draws a picture on the triangles of `mesh` for which `isBelow` is true. `layer` counts the pictures that
/// lie under this one. Null when it covers none of them. Cannot be picked.
[[nodiscard]] vtkSmartPointer<vtkActor> MakeDecalActor(vtkPolyData* mesh, const std::function<bool(vtkIdType)>& isBelow,
                                                       const DecalLook& decal, int layer);

} // namespace spark3d::viewport
