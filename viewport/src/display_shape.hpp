#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>
#include <vtkSmartPointer.h>

class IVtkTools_ShapeDataSource;
class TopoDS_Edge;
class gp_Trsf;
class vtkAlgorithm;
class vtkPolyData;

namespace spark3d::viewport {

/// Copies the topology but shares the geometry. Drawing a shape stores its triangles on the
/// topology, and the document's own shape must stay free of them: OCCT would otherwise measure
/// bounding boxes and export meshes from the display triangles.
[[nodiscard]] TopoDS_Shape CopyForDisplay(const kernel::Shape& shape);
/// OCCT's display code meshes shapes with whichever mesher is registered. The standard one registers
/// itself, but a static build such as the iPad app drops that code because nothing else calls it.
void EnsureMesher();
/// The same triangles or lines at another place. Only the points and the normals take memory again.
[[nodiscard]] vtkSmartPointer<vtkPolyData> MovedMesh(vtkPolyData* mesh, const gp_Trsf& to);
/// The triangles that a body is drawn with.
[[nodiscard]] vtkSmartPointer<vtkAlgorithm> FacesOf(IVtkTools_ShapeDataSource* source, bool isMesh);
/// The lines of its edges.
[[nodiscard]] vtkSmartPointer<vtkAlgorithm> EdgesOf(IVtkTools_ShapeDataSource* source);
/// Whether a surface goes on behind an edge as if there was none, such as where one turn of a thread
/// meets the next. Simple surfaces are left out, because the parts of a divided one are meant to be seen.
[[nodiscard]] bool IsContinued(const TopoDS_Edge& edge);

} // namespace spark3d::viewport
