#include "spark3d/kernel/mesh_shape.hpp"

#include "mesh_shape_parts.hpp"
#include "occt_helpers.hpp"

#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <gp_Trsf.hxx>

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace spark3d::kernel::mesh_parts {

namespace {

bool IsMeshFace(const TopoDS_Shape& face) {
    TopLoc_Location place;
    return BRep_Tool::Surface(TopoDS::Face(face), place).IsNull();
}

} // namespace

} // namespace spark3d::kernel::mesh_parts

namespace spark3d::kernel {

using namespace mesh_parts;

std::size_t EstimateFaces(const Triangles& in) {
    ClosedMesh mesh;
    ClosedGaps gaps;
    if (!HasValidCorners(in) || !JoinIntoClosedMesh(in, RoundingOf(in.points), &gaps, mesh).empty()) {
        return CountFlatGroups(in);
    }
    std::vector<Index> flatOf;
    auto flats = FindFlatRegions(mesh, flatOf);
    const auto rounds = FindRoundRegions(mesh, flats, flatOf); // Can split some of `flats`
    std::size_t faces = flats.size() + rounds.size();
    for (const auto& round : rounds) {
        faces -= round.facets.size();
    }
    return faces;
}

MeshFaces FindMeshFaces(const Triangles& in) {
    MeshFaces out;
    out.of.assign(in.corners.size(), -1);
    if (!HasValidCorners(in)) {
        return out;
    }
    ClosedMesh mesh;
    mesh.tolerance = RoundingOf(in.points);
    const auto joined = JoinPoints(in.points, mesh.tolerance, mesh.points);
    std::vector<std::size_t> origin; // Of each triangle with an area
    for (std::size_t t = 0; t < in.corners.size(); ++t) {
        const auto& [a, b, c] = in.corners[t];
        const std::array<Index, 3> corners{joined[a], joined[b], joined[c]};
        if (corners[0] != corners[1] && corners[1] != corners[2] && corners[2] != corners[0]) {
            mesh.corners.push_back(corners);
            origin.push_back(t);
        }
    }
    if (mesh.corners.empty()) {
        return out;
    }
    static_cast<void>(FindTwins(mesh));
    for (Index half = 0; half < mesh.twins.size(); ++half) {
        // A triangle is its own neighbour where no single other one follows, so that a search ends there.
        mesh.twins[half] = mesh.twins[half] == kNone ? half : mesh.twins[half];
    }
    mesh.parts.assign(mesh.corners.size(), 0);
    mesh.partCount = 1;
    std::vector<Index> flatOf;
    auto flats = FindFlatRegions(mesh, flatOf);
    const auto rounds = FindRoundRegions(mesh, flats, flatOf); // Can split some of `flats`
    std::vector<Index> places;
    const auto regions = Mix(flats, flatOf, rounds, places);
    out.kinds.assign(regions.flats.size(), MeshFaces::Kind::Plane);
    for (const auto& round : regions.rounds) {
        switch (round.surface.kind) {
        case RoundSurface::Kind::Cylinder: out.kinds.push_back(MeshFaces::Kind::Cylinder); break;
        case RoundSurface::Kind::Cone: out.kinds.push_back(MeshFaces::Kind::Cone); break;
        case RoundSurface::Kind::Sphere: out.kinds.push_back(MeshFaces::Kind::Ball); break;
        case RoundSurface::Kind::Torus: out.kinds.push_back(MeshFaces::Kind::Ring); break;
        case RoundSurface::Kind::Plane:
        case RoundSurface::Kind::Heights: out.kinds.push_back(MeshFaces::Kind::Plane); break; // Never found in a mesh
        }
    }
    for (std::size_t t = 0; t < origin.size(); ++t) {
        out.of[origin[t]] = static_cast<int>(regions.regionOf[t]);
    }
    return out;
}

Result<Shape> MakeMeshShape(const Triangles& mesh) {
    if (!HasValidCorners(mesh)) {
        return Result<Shape>::Failure("The mesh has no triangles, or a triangle without a corner");
    }
    return Guarded("The mesh could not be stored", [&]() {
        // Corners that no triangle uses would make the body look larger than it is.
        std::vector<int> places(mesh.points.size(), 0);
        int used = 0;
        for (const auto& corners : mesh.corners) {
            for (const Index i : corners) {
                if (places[i] == 0) {
                    places[i] = ++used;
                }
            }
        }
        const Handle(Poly_Triangulation) data =
            new Poly_Triangulation(used, static_cast<int>(mesh.corners.size()), false);
        for (std::size_t i = 0; i < places.size(); ++i) {
            if (places[i] > 0) {
                data->SetNode(places[i], ToPoint(mesh.points[i]));
            }
        }
        for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
            const auto& [a, b, c] = mesh.corners[t];
            data->SetTriangle(static_cast<int>(t) + 1, Poly_Triangle(places[a], places[b], places[c]));
        }
        TopoDS_Face face;
        BRep_Builder().MakeFace(face, data);
        return Result<Shape>::Success(WrapShape(face));
    });
}

bool IsMesh(const Shape& shape) {
    if (shape.IsNull()) {
        return false;
    }
    for (TopExp_Explorer faces(UnwrapShape(shape), TopAbs_FACE); faces.More(); faces.Next()) {
        if (IsMeshFace(faces.Current())) {
            return true;
        }
    }
    return false;
}

Triangles TrianglesOf(const Shape& mesh) {
    Triangles out;
    if (mesh.IsNull()) {
        return out;
    }
    for (TopExp_Explorer faces(UnwrapShape(mesh), TopAbs_FACE); faces.More(); faces.Next()) {
        const TopoDS_Face face = TopoDS::Face(faces.Current());
        TopLoc_Location place;
        const auto data = IsMeshFace(face) ? BRep_Tool::Triangulation(face, place) : Handle(Poly_Triangulation)();
        if (data.IsNull()) {
            continue;
        }
        const gp_Trsf move = place.Transformation();
        const bool turned = (face.Orientation() == TopAbs_REVERSED) != move.IsNegative();
        const auto base = static_cast<Index>(out.points.size());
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
            out.corners.push_back(
                {base + static_cast<Index>(a - 1), base + static_cast<Index>(b - 1), base + static_cast<Index>(c - 1)});
        }
    }
    return out;
}

Result<Shape> TransformedMesh(const Shape& mesh, const gp_Trsf& transform) {
    Triangles moved = TrianglesOf(mesh);
    for (auto& p : moved.points) {
        const gp_Pnt to = gp_Pnt(p.x, p.y, p.z).Transformed(transform);
        p = {to.X(), to.Y(), to.Z()};
    }
    if (transform.IsNegative()) {
        for (auto& t : moved.corners) {
            std::swap(t[1], t[2]); // Keeps the outside outside
        }
    }
    return MakeMeshShape(moved);
}

Shape WithoutMeshes(const Shape& shape) {
    if (!IsMesh(shape)) {
        return shape;
    }
    const TopoDS_Shape& source = UnwrapShape(shape);
    if (source.ShapeType() != TopAbs_COMPOUND) {
        return {};
    }
    TopoDS_Compound rest;
    BRep_Builder builder;
    builder.MakeCompound(rest);
    bool any = false;
    for (TopoDS_Iterator part(source); part.More(); part.Next()) {
        if (const Shape kept = WithoutMeshes(WrapShape(part.Value())); !kept.IsNull()) {
            builder.Add(rest, UnwrapShape(kept));
            any = true;
        }
    }
    return any ? WrapShape(rest) : Shape();
}

} // namespace spark3d::kernel
