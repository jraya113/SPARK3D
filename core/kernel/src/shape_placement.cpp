#include "spark3d/kernel/shape_placement.hpp"

#include "shape_impl.hpp"
#include "slivers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomAbs_JoinType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <set>
#include <string>

namespace spark3d::kernel {

namespace {

using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

template <typename T, typename Action>
Result<T> Guarded(const char* name, const Action& action) {
    try {
        return action();
    } catch (const Standard_Failure& ex) {
        return Result<T>::Failure(std::string(name) + ": " +
                                  (ex.what() ? ex.what() : "geometry kernel error"));
    }
}

gp_Pnt ToPoint(const Vec3& v) {
    return {v.x, v.y, v.z};
}

gp_Dir ToDirection(const Vec3& v) {
    return {v.x, v.y, v.z}; // Throws Standard_Failure for a zero vector.
}

Result<Shape> Transformed(const Shape& shape, const gp_Trsf& transform) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("Cannot place an empty shape");
    }
    if (IsMesh(shape)) {
        return TransformedMesh(shape, transform);
    }
    return Result<Shape>::Success(
        WrapShape(BRepBuilderAPI_Transform(UnwrapShape(shape), transform, true).Shape()));
}

} // namespace

Result<Shape> TranslateShape(const Shape& shape, const Vec3& offset) {
    return Guarded<Shape>("TranslateShape", [&] {
        gp_Trsf transform;
        transform.SetTranslation(gp_Vec(offset.x, offset.y, offset.z));
        return Transformed(shape, transform);
    });
}

Result<Shape> RotateShape(const Shape& shape, const Axis3& axis, double angleDegrees) {
    return Guarded<Shape>("RotateShape", [&] {
        gp_Trsf transform;
        transform.SetRotation(gp_Ax1(ToPoint(axis.origin), ToDirection(axis.direction)),
                              angleDegrees * std::numbers::pi / 180.0);
        return Transformed(shape, transform);
    });
}

Result<Shape> ScaleShape(const Shape& shape, const Vec3& center, double factor) {
    return Guarded<Shape>("ScaleShape", [&] {
        if (factor < 1.0e-6) {
            return Result<Shape>::Failure("The scale must be larger than zero");
        }
        gp_Trsf transform;
        transform.SetScale(ToPoint(center), factor);
        return Transformed(shape, transform);
    });
}

Result<Shape> PlaceOnFrame(const Shape& shape, const Plane3& frame) {
    return Guarded<Shape>("PlaceOnFrame", [&] {
        gp_Trsf transform;
        transform.SetTransformation(
            gp_Ax3(ToPoint(frame.origin), ToDirection(frame.normal), ToDirection(frame.xDir)),
            gp_Ax3());
        return Transformed(shape, transform);
    });
}

Result<Shape> UniteSolids(const std::vector<Shape>& shapes) {
    return Guarded<Shape>("UniteSolids", [&] {
        ShapeMap solids;
        for (const auto& shape : shapes) {
            TopExp::MapShapes(UnwrapShape(shape), TopAbs_SOLID, solids);
        }
        if (solids.IsEmpty()) {
            return Result<Shape>::Failure("UniteSolids: there are no solids to unite");
        }
        if (solids.Extent() == 1) {
            return Result<Shape>::Success(WrapShape(solids.FindKey(1)));
        }
        NCollection_List<TopoDS_Shape> first;
        NCollection_List<TopoDS_Shape> others;
        first.Append(solids.FindKey(1));
        for (int i = 2; i <= solids.Extent(); ++i) {
            others.Append(solids.FindKey(i));
        }
        const auto fused = [&](double nearly) {
            BRepAlgoAPI_Fuse fuse;
            fuse.SetArguments(first);
            fuse.SetTools(others);
            fuse.SetFuzzyValue(nearly);
            fuse.Build();
            return fuse.IsDone() ? fuse.Shape() : TopoDS_Shape();
        };
        TopoDS_Shape whole = fused(0.0);
        if (whole.IsNull()) {
            return Result<Shape>::Failure("UniteSolids: could not unite the solids");
        }
        if (detail::HasSlivers(whole)) {
            const TopoDS_Shape clean = fused(detail::kNearly);
            if (!clean.IsNull() && detail::IsCleaner(clean, whole)) {
                whole = clean;
            }
        }
        ShapeUpgrade_UnifySameDomain unify(whole, true, true, false);
        unify.Build();
        const Shape united = WrapShape(unify.Shape());
        const auto report = KernelAdapter::Validate(united);
        return report.isValid ? Result<Shape>::Success(united)
                              : Result<Shape>::Failure("UniteSolids: " + report.message);
    });
}

Result<Shape> OuterBoundary(const Shape& face) {
    return Guarded<Shape>("OuterBoundary", [&] {
        const TopoDS_Shape& shape = UnwrapShape(face);
        if (shape.IsNull() || shape.ShapeType() != TopAbs_FACE) {
            return Result<Shape>::Failure("OuterBoundary: a face is required");
        }
        const TopoDS_Wire wire = BRepTools::OuterWire(TopoDS::Face(shape));
        if (wire.IsNull()) {
            return Result<Shape>::Failure("OuterBoundary: the face has no boundary");
        }
        return Result<Shape>::Success(WrapShape(wire));
    });
}

Result<Shape> FillFace(const Shape& face, double margin) {
    return Guarded<Shape>("FillFace", [&] {
        const auto outer = OuterBoundary(face);
        if (!outer) {
            return outer;
        }
        const TopoDS_Wire wire = TopoDS::Wire(UnwrapShape(outer.value));
        const BRepBuilderAPI_MakeFace filled(wire, true);
        if (!filled.IsDone()) {
            return Result<Shape>::Failure("Select a flat face");
        }
        if (std::abs(margin) < 1.0e-9) {
            return Result<Shape>::Success(WrapShape(filled.Face()));
        }
        BRepOffsetAPI_MakeOffset offset(filled.Face(), GeomAbs_Intersection);
        offset.Perform(margin);
        if (!offset.IsDone() || offset.Shape().IsNull() || offset.Shape().ShapeType() != TopAbs_WIRE) {
            return Result<Shape>::Failure("The margin does not fit this face");
        }
        const BRepBuilderAPI_MakeFace grown(TopoDS::Wire(offset.Shape()), true);
        if (!grown.IsDone()) {
            return Result<Shape>::Failure("The margin does not fit this face");
        }
        return Result<Shape>::Success(WrapShape(grown.Face()));
    });
}

Result<Shape> LargestSolid(const Shape& shape) {
    return Guarded<Shape>("LargestSolid", [&] {
        ShapeMap solids;
        TopExp::MapShapes(UnwrapShape(shape), TopAbs_SOLID, solids);
        Shape best;
        double most = 0.0;
        for (int i = 1; i <= solids.Extent(); ++i) {
            const Shape solid = WrapShape(solids.FindKey(i));
            const auto volume = KernelAdapter::ComputeVolume(solid);
            if (volume && volume.value > most) {
                most = volume.value;
                best = solid;
            }
        }
        return most > 0.0 ? Result<Shape>::Success(best) : Result<Shape>::Failure("Nothing is left of the body");
    });
}

std::vector<int> EdgesOfFace(const Shape& shape, int faceIndex) {
    std::vector<int> out;
    const auto face = KernelAdapter::GetFaceSubShape(shape, faceIndex);
    if (face) {
        ShapeMap all;
        ShapeMap own;
        TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, all);
        TopExp::MapShapes(UnwrapShape(face.value), TopAbs_EDGE, own);
        for (int i = 1; i <= own.Extent(); ++i) {
            out.push_back(all.FindIndex(own.FindKey(i)) - 1);
        }
    }
    return out;
}

bool IsSeam(const Shape& shape, int faceIndex, int edgeIndex) {
    const auto face = KernelAdapter::GetFaceSubShape(shape, faceIndex);
    const auto edge = KernelAdapter::GetEdgeSubShape(shape, edgeIndex);
    return face && edge && BRep_Tool::IsClosed(TopoDS::Edge(UnwrapShape(edge.value)), TopoDS::Face(UnwrapShape(face.value)));
}

TopologyHistory JoinHistories(const TopologyHistory& first, const TopologyHistory& second) {
    const auto join = [](const auto& a, const auto& b) {
        std::vector<std::vector<int>> out;
        for (const auto& middle : a) {
            std::set<int> images;
            for (const int index : middle) {
                const auto& next = b.at(static_cast<std::size_t>(index));
                images.insert(next.begin(), next.end());
            }
            out.emplace_back(images.begin(), images.end());
        }
        return out;
    };
    return {join(first.faces, second.faces), join(first.edges, second.edges)};
}

bool IsClosedEdge(const Shape& edge) {
    const TopoDS_Shape& shape = UnwrapShape(edge);
    return !shape.IsNull() && shape.ShapeType() == TopAbs_EDGE && BRep_Tool::IsClosed(shape);
}

bool IsHoleWall(const Shape& shape, int faceIndex) {
    const auto face = KernelAdapter::GetFaceSubShape(shape, faceIndex);
    if (!face) {
        return false;
    }
    const BRepAdaptor_Surface surface(TopoDS::Face(UnwrapShape(face.value)));
    return surface.GetType() == GeomAbs_Cylinder &&
           surface.Cylinder().Direct() == (UnwrapShape(face.value).Orientation() == TopAbs_REVERSED);
}

Result<CylinderFace> DescribeCylinderFace(const Shape& shape, int faceIndex) {
    return Guarded<CylinderFace>("DescribeCylinderFace", [&] {
        const auto face = KernelAdapter::GetFaceSubShape(shape, faceIndex);
        if (!face) {
            return Result<CylinderFace>::Failure(face.error);
        }
        const BRepAdaptor_Surface surface(TopoDS::Face(UnwrapShape(face.value)));
        if (surface.GetType() != GeomAbs_Cylinder) {
            return Result<CylinderFace>::Failure("The face is not cylindrical");
        }
        const gp_Cylinder cylinder = surface.Cylinder();
        const gp_Dir direction = cylinder.Axis().Direction();
        const double start = std::min(surface.FirstVParameter(), surface.LastVParameter());
        const double end = std::max(surface.FirstVParameter(), surface.LastVParameter());
        const gp_Pnt origin = cylinder.Location().Translated(gp_Vec(direction) * start);

        CylinderFace out;
        out.axis = {{origin.X(), origin.Y(), origin.Z()},
                    {direction.X(), direction.Y(), direction.Z()}};
        out.radius = cylinder.Radius();
        out.length = end - start;
        return Result<CylinderFace>::Success(out);
    });
}

Result<double> DescribeConeLean(const Shape& shape, int faceIndex) {
    return Guarded<double>("DescribeConeLean", [&] {
        const auto face = KernelAdapter::GetFaceSubShape(shape, faceIndex);
        if (!face) {
            return Result<double>::Failure(face.error);
        }
        const BRepAdaptor_Surface surface(TopoDS::Face(UnwrapShape(face.value)));
        if (surface.GetType() != GeomAbs_Cone) {
            return Result<double>::Failure("The face is not a cone");
        }
        return Result<double>::Success(std::abs(surface.Cone().SemiAngle()) * 180.0 / std::numbers::pi);
    });
}

std::vector<Shape> SolidsIn(const Shape& shape) {
    std::vector<Shape> found;
    if (shape.IsNull()) {
        return found;
    }
    ShapeMap solids;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_SOLID, solids);
    for (int i = 1; i <= solids.Extent(); ++i) {
        found.push_back(WrapShape(solids.FindKey(i)));
    }
    return found;
}

Result<Shape> MakeCompound(const std::vector<Shape>& shapes) {
    if (shapes.empty()) {
        return Result<Shape>::Failure("There are no shapes to group");
    }
    BRep_Builder builder;
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    for (const auto& shape : shapes) {
        if (shape.IsNull()) {
            return Result<Shape>::Failure("A shape to group is empty");
        }
        builder.Add(compound, UnwrapShape(shape));
    }
    return Result<Shape>::Success(WrapShape(compound));
}

int CountConnectedParts(const Shape& shape) {
    if (shape.IsNull()) {
        return 0;
    }
    ShapeMap faces;
    ShapeMap edges;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faces);
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edges);

    std::vector<int> group(static_cast<std::size_t>(faces.Extent()));
    std::iota(group.begin(), group.end(), 0);
    const auto rootOf = [&group](int i) {
        while (group[static_cast<std::size_t>(i)] != i) {
            i = group[static_cast<std::size_t>(i)];
        }
        return i;
    };
    std::vector<int> firstFaceOfEdge(static_cast<std::size_t>(edges.Extent()), -1);
    for (int f = 0; f < faces.Extent(); ++f) {
        ShapeMap ownEdges;
        TopExp::MapShapes(faces.FindKey(f + 1), TopAbs_EDGE, ownEdges);
        for (int e = 1; e <= ownEdges.Extent(); ++e) {
            int& first = firstFaceOfEdge[static_cast<std::size_t>(edges.FindIndex(ownEdges.FindKey(e)) - 1)];
            if (first < 0) {
                first = f;
            } else {
                group[static_cast<std::size_t>(rootOf(f))] = rootOf(first);
            }
        }
    }
    std::set<int> roots;
    for (int f = 0; f < faces.Extent(); ++f) {
        roots.insert(rootOf(f));
    }
    return static_cast<int>(roots.size());
}

} // namespace spark3d::kernel
