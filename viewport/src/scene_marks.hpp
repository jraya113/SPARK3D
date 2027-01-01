#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <vector>

class vtkActor;
class vtkActor2D;

namespace spark3d::viewport {

/// Three axes of this length at each place, in red, green and blue.
[[nodiscard]] vtkSmartPointer<vtkActor> MakeFrames(const std::vector<kernel::Plane3>& places, double length);
/// The usual sign of a center of mass: a circle with two dark and two white quarters. The radius is in pixels.
[[nodiscard]] std::array<vtkSmartPointer<vtkActor2D>, 2> MakeCenterMark(const kernel::Vec3& at, double radius);

} // namespace spark3d::viewport
