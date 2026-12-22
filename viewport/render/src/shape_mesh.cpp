#include "spark3d/render/shape_mesh.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepLib_ToolTriangulatedShape.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::render {

namespace {

constexpr double kAngle = 0.12;          // Between neighboring triangles of a curved face, in radians
constexpr double kPartOfSize = 1.0 / 4000.0;
constexpr float kSharp = 0.94F;          // Cosine. Faces that meet at more than 20 degrees

Vec3f ToVec(const gp_XYZ& p) {
    return {static_cast<float>(p.X()), static_cast<float>(p.Y()), static_cast<float>(p.Z())};
}

/// The points of an edge as one of its faces sees them.
struct Side {
    std::vector<Vec3f> points;
    std::vector<Vec3f> normals;
};

} // namespace

kernel::Result<std::shared_ptr<const Mesh>> MeshOfShape(const std::string& bodyId, const kernel::Shape& shape) {
    using Out = kernel::Result<std::shared_ptr<const Mesh>>;
    const TopoDS_Shape& source = kernel::OcctShape(shape);
    if (source.IsNull()) {
        return Out::Failure("The body is empty");
    }
    try {
        // Meshing writes to the shape, and the document and the 3D view share this one.
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(source, true, false).Shape();
        Bnd_Box box;
        BRepBndLib::Add(copy, box);
        if (box.IsVoid()) {
            return Out::Failure("The body is empty");
        }
        const double size = std::sqrt(box.SquareExtent());
        const BRepMesh_IncrementalMesh mesher(copy, std::max(1.0e-4, size * kPartOfSize), false, kAngle, true);

        auto mesh = std::make_shared<Mesh>();
        mesh->bodyId = bodyId;
        NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
        NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
        TopExp::MapShapes(copy, TopAbs_FACE, faces);
        TopExp::MapShapes(copy, TopAbs_EDGE, edges);
        std::vector<std::vector<Side>> sides(static_cast<std::size_t>(edges.Extent()));

        for (int f = 1; f <= faces.Extent(); ++f) {
            const TopoDS_Face face = TopoDS::Face(faces(f));
            TopLoc_Location location;
            const auto triangulation = BRep_Tool::Triangulation(face, location);
            if (triangulation.IsNull()) {
                continue;
            }
            if (!triangulation->HasNormals()) {
                BRepLib_ToolTriangulatedShape::ComputeNormals(face, triangulation);
            }
            const gp_Trsf placed = location.Transformation();
            const bool turned = face.Orientation() == TopAbs_REVERSED;
            const auto first = static_cast<std::uint32_t>(mesh->positions.size());
            for (int i = 1; i <= triangulation->NbNodes(); ++i) {
                mesh->positions.push_back(ToVec(triangulation->Node(i).Transformed(placed).XYZ()));
                const gp_Dir normal = triangulation->Normal(i).Transformed(placed);
                mesh->normals.push_back(turned ? -ToVec(normal.XYZ()) : ToVec(normal.XYZ()));
            }
            for (int i = 1; i <= triangulation->NbTriangles(); ++i) {
                int a = 0;
                int b = 0;
                int c = 0;
                triangulation->Triangle(i).Get(a, b, c);
                if (turned) {
                    std::swap(b, c);
                }
                mesh->triangles.push_back({first + static_cast<std::uint32_t>(a) - 1U, first + static_cast<std::uint32_t>(b) - 1U,
                                           first + static_cast<std::uint32_t>(c) - 1U});
                mesh->faceOfTriangle.push_back(f - 1);
            }
            for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
                const auto line = BRep_Tool::PolygonOnTriangulation(edge, triangulation, location);
                if (line.IsNull() || BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                Side side;
                for (int i = 1; i <= line->NbNodes(); ++i) {
                    const auto node = first + static_cast<std::uint32_t>(line->Node(i)) - 1U;
                    side.points.push_back(mesh->positions[node]);
                    side.normals.push_back(mesh->normals[node]);
                }
                sides[static_cast<std::size_t>(edges.FindIndex(edge) - 1)].push_back(std::move(side));
            }
        }
        if (mesh->triangles.empty()) {
            return Out::Failure("The body has no faces");
        }
        for (std::size_t e = 0; e < sides.size(); ++e) {
            if (sides[e].size() != 2 || sides[e][0].points.size() != sides[e][1].points.size()) {
                continue; // The border of a surface, or a seam that some meshes split differently
            }
            const Side& a = sides[e][0];
            const Side& b = sides[e][1];
            for (std::size_t i = 0; i + 1 < a.points.size(); ++i) {
                const Vec3f normalA = Normalized(a.normals[i] + a.normals[i + 1]);
                const Vec3f normalB = Normalized(b.normals[i] + b.normals[i + 1]);
                if (Dot(normalA, normalB) < kSharp) {
                    mesh->sharpEdges.push_back({a.points[i], a.points[i + 1], normalA, normalB, static_cast<int>(e)});
                }
            }
        }
        return Out::Success(std::move(mesh));
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The body cannot be turned into triangles: ") + failure.what());
    }
}

} // namespace spark3d::render
