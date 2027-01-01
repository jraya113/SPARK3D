#pragma once

#include "spark3d/kernel/weld_beads.hpp"

#include <vtkSmartPointer.h>

#include <functional>
#include <vector>

class TopoDS_Face;
class vtkActor;
class vtkMapper;
class vtkPolyData;

namespace spark3d::viewport {

/// The ripples of a weld. The graphics card shades the outside of the bead as if they were there. The solid stays smooth,
/// so its volume, its files and its strength know nothing of them.

/// The name of the point values that say where a point lies on its weld: how many ripples from the start, how far
/// from the middle to the side (-1 to 1), and 1 on the outside of the bead. All 0 elsewhere. They are the texture
/// coordinates of the mesh, for the reason that thread_look.hpp gives.
inline constexpr const char* kBeadPlaces = "BeadPlaces";

/// A copy of the mesh that knows its ripples, or the mesh itself when no face is the outside of a bead. `faces` are those
/// of the body, `idOf` gives the number of the cells of a face.
[[nodiscard]] vtkSmartPointer<vtkPolyData> WithRipples(vtkPolyData* mesh, const std::vector<kernel::WeldSection>& sections,
                                                       const std::vector<TopoDS_Face>& faces,
                                                       const std::function<long long(const TopoDS_Face&)>& idOf);

/// Whether the mapper shows a mesh with ripples.
[[nodiscard]] bool HasRipples(vtkMapper* mapper);
/// Lets the actor draw the ripples of its mesh, if there are any.
void ShadeRipples(vtkActor* actor);

} // namespace spark3d::viewport
