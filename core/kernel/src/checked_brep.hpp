#pragma once

#include <TopoDS_Shape.hxx>

#include <string_view>

namespace spark3d::kernel {

/// Reads a shape in the BREP text format like BRepTools::Read. Open CASCADE itself uses the numbers that name
/// other shapes, places and mesh points, or count the points of a mesh, without looking whether they can be true.
/// Here a wrong one is a Standard_OutOfRange. A text that ends too early is a std::ios_base::failure.
[[nodiscard]] TopoDS_Shape ReadCheckedBrep(std::string_view text);

} // namespace spark3d::kernel
