#include "occt_helpers.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::kernel {

Result<Triangles> MeshFromShape(const Shape& shape, double deflection) {
    using Out = Result<Triangles>;
    if (shape.IsNull()) {
        return Out::Failure("Select a body first");
    }
    if (IsMesh(shape)) {
        return Out::Success(TrianglesOf(shape));
    }
    return Guarded("The body could not be divided into triangles", [&]() {
        // A copy, because the triangles would stay with the faces that the 3D view shows.
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(UnwrapShape(shape), true, false).Shape();
        Bnd_Box box;
        BRepBndLib::AddOptimal(copy, box, false, false);
        const double size = box.IsVoid() ? 1.0 : std::sqrt(box.SquareExtent());
        const double chord = deflection > 0.0 ? std::max(deflection, size * 1.0e-6) : size * 5.0e-4;
        const BRepMesh_IncrementalMesh mesher(copy, chord, false, 0.25, true);
        Triangles out;
        for (TopExp_Explorer faces(copy, TopAbs_FACE); faces.More(); faces.Next()) {
            const TopoDS_Face& face = TopoDS::Face(faces.Current());
            TopLoc_Location place;
            const auto data = BRep_Tool::Triangulation(face, place);
            if (data.IsNull()) {
                return Out::Failure("The body could not be divided into triangles");
            }
            const gp_Trsf move = place.Transformation();
            const bool turned = (face.Orientation() == TopAbs_REVERSED) != move.IsNegative();
            const auto base = static_cast<std::uint32_t>(out.points.size());
            for (int i = 1; i <= data->NbNodes(); ++i) {
                const gp_Pnt p = data->Node(i).Transformed(move);
                out.points.push_back({p.X(), p.Y(), p.Z()});
            }
            for (int i = 1; i <= data->NbTriangles(); ++i) {
                int a = 0;
                int b = 0;
                int c = 0;
                data->Triangle(i).Get(a, b, c);
                if (turned) {
                    std::swap(b, c);
                }
                const auto corner = [&](int node) { return base + static_cast<std::uint32_t>(node - 1); };
                out.corners.push_back({corner(a), corner(b), corner(c)});
            }
        }
        return Out::Success(JoinCorners(out));
    });
}

} // namespace spark3d::kernel
