#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "surface_work.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_Surface.hxx>
#include <Precision.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// Commands that change a surface: extend, patch, trim, divide, and replace a face with it.
namespace spark3d::kernel::surface_work {

namespace {

bool HasSolid(const TopoDS_Shape& shape) {
    return !SubShapes(shape, TopAbs_SOLID).IsEmpty();
}

/// Joins faces that lie in one plane or on one cylinder.
TopoDS_Shape Merged(const TopoDS_Shape& shape) {
    ShapeUpgrade_UnifySameDomain unify(shape, true, true, false);
    unify.Build();
    return unify.Shape();
}

TopoDS_Shape Pieces(const TopoDS_Shape& shape, const TopoDS_Shape& tool) {
    NCollection_List<TopoDS_Shape> objects;
    NCollection_List<TopoDS_Shape> tools;
    objects.Append(CopyOf(shape));
    tools.Append(CopyOf(tool));
    BRepAlgoAPI_Splitter split;
    split.SetArguments(objects);
    split.SetTools(tools);
    split.Build();
    return split.IsDone() ? split.Shape() : TopoDS_Shape();
}

/// A point inside a face, also when the middle of the face is a hole.
std::optional<gp_Pnt> PointIn(const TopoDS_Face& face) {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const BRepTopAdaptor_FClass2d inside(face, 1.0e-7);
    for (const int steps : {2, 5, 13, 37}) {
        for (int i = 1; i < steps; ++i) {
            for (int j = 1; j < steps; ++j) {
                const gp_Pnt2d uv(u0 + (u1 - u0) * i / steps, v0 + (v1 - v0) * j / steps);
                if (inside.Perform(uv) == TopAbs_IN) {
                    return BRep_Tool::Surface(face)->Value(uv.X(), uv.Y());
                }
            }
        }
    }
    return std::nullopt;
}

/// How far a point lies in front of a surface. Negative behind it.
std::optional<double> HeightOver(const gp_Pnt& point, const TopoDS_Shape& surface) {
    const BRepExtrema_DistShapeShape nearest(BRepBuilderAPI_MakeVertex(point).Vertex(), surface);
    if (!nearest.IsDone()) {
        return std::nullopt;
    }
    std::optional<double> height;
    for (int i = 1; i <= nearest.NbSolution(); ++i) {
        TopoDS_Shape face = nearest.SupportOnShape2(i);
        if (face.ShapeType() != TopAbs_FACE) {
            // At a rim or a corner, the face beside it tells the side.
            Faces beside;
            TopExp::MapShapesAndAncestors(surface, face.ShapeType(), TopAbs_FACE, beside);
            if (!beside.Contains(face) || beside.FindFromKey(face).IsEmpty()) {
                continue;
            }
            face = beside.FindFromKey(face).First();
        }
        const gp_Pnt foot = nearest.PointOnShape2(i);
        const Handle(Geom_Surface) geometry = BRep_Tool::Surface(TopoDS::Face(face));
        const GeomAPI_ProjectPointOnSurf projection(foot, geometry);
        if (projection.NbPoints() == 0) {
            continue;
        }
        double u = 0.0;
        double v = 0.0;
        projection.LowerDistanceParameters(u, v);
        GeomLProp_SLProps properties(geometry, u, v, 1, 1.0e-9);
        if (!properties.IsNormalDefined()) {
            continue;
        }
        const double found = (face.Orientation() == TopAbs_REVERSED ? -1.0 : 1.0) *
                             gp_Vec(foot, point).Dot(gp_Vec(properties.Normal()));
        if (!height || std::abs(found) > std::abs(*height)) {
            height = found;
        }
    }
    return height;
}

} // namespace

} // namespace spark3d::kernel::surface_work

namespace spark3d::kernel {

using namespace surface_work;

Result<Shape> ExtendAtEdges(const Shape& surface, const std::vector<int>& edges, double distance) {
    return Guarded("The surface could not be extended", [&]() -> Out {
        if (distance < Precision::Confusion()) {
            return Out::Failure("The distance must be positive");
        }
        const TopoDS_Shape body = CopyOf(UnwrapShape(surface));
        if (HasSolid(body)) {
            return Out::Failure("Select edges of a surface, not of a solid");
        }
        const auto sides = SidesOf(body, edges);
        if (!sides) {
            return Out::Failure(sides.error);
        }
        std::vector<TopoDS_Shape> parts{body};
        struct End {
            gp_Pnt corner;
            gp_Dir along; // Into the edge
            gp_Dir ahead;
            gp_Dir normal;
        };
        std::vector<End> ends;
        for (const auto& own : sides.value) {
            if (own.size() != 1 || BRep_Tool::IsClosed(own[0].edge, own[0].face)) {
                return Out::Failure("Select open edges of the surface. This edge already joins two faces");
            }
            const Side& side = own[0];
            parts.push_back(Strip(
                side.edge,
                [&](double at) {
                    const auto frame = FrameAt(side, at);
                    return frame ? std::optional(frame->ahead) : std::nullopt;
                },
                distance));
            if (parts.back().IsNull()) {
                return Out::Failure("The surface has no clear direction at this edge");
            }
            const BRepAdaptor_Curve curve(side.edge);
            if (curve.GetType() == GeomAbs_Line) {
                const double first = curve.FirstParameter();
                const double last = curve.LastParameter();
                const auto a = FrameAt(side, first);
                const auto b = FrameAt(side, last);
                if (a && b) {
                    const gp_Dir run(gp_Vec(a->at, b->at));
                    ends.push_back({a->at, run, a->ahead, a->normal});
                    ends.push_back({b->at, run.Reversed(), b->ahead, b->normal});
                }
            }
        }
        // Two straight strips leave a gap at an outer corner between them.
        for (std::size_t i = 0; i < ends.size(); ++i) {
            for (std::size_t j = i + 1; j < ends.size(); ++j) {
                const End& a = ends[i];
                const End& b = ends[j];
                if (a.corner.Distance(b.corner) > kSewing || !a.normal.IsEqual(b.normal, 1.0e-6) ||
                    a.along.IsParallel(b.along, 1.0e-6)) {
                    continue;
                }
                if (gp_Vec(a.ahead).Dot(gp_Vec(b.along)) > 0.0) {
                    return Out::Failure("Two of the edges meet at an inner corner. Extend one of them at a time");
                }
                const gp_Vec sum = gp_Vec(a.ahead) + gp_Vec(b.ahead);
                const gp_Vec reach = sum * (distance / (1.0 + a.ahead.Dot(b.ahead)));
                BRepBuilderAPI_MakePolygon ring(a.corner, a.corner.Translated(gp_Vec(a.ahead) * distance),
                                                a.corner.Translated(reach),
                                                a.corner.Translated(gp_Vec(b.ahead) * distance), true);
                parts.push_back(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face());
            }
        }
        return CheckedSurface(Merged(Sewn(parts)), "The surface would cross itself. Use a smaller distance");
    });
}

Result<Shape> PatchEdges(const Shape& body, const std::vector<int>& edges, bool tangent) {
    return Guarded("The patch could not be made", [&]() -> Out {
        const TopoDS_Shape source = CopyOf(UnwrapShape(body));
        const auto sides = SidesOf(source, edges);
        if (!sides) {
            return Out::Failure(sides.error);
        }
        const auto loop = MakePathFromEdges(body, edges);
        const char* notClosed = "The edges do not form a closed loop";
        if (!loop) {
            return Out::Failure(notClosed);
        }
        const TopoDS_Wire wire = TopoDS::Wire(UnwrapShape(loop.value));
        const BRepAdaptor_CompCurve around(wire);
        if (around.Value(around.FirstParameter()).Distance(around.Value(around.LastParameter())) > kSewing) {
            return Out::Failure(notClosed);
        }
        if (!tangent) {
            const BRepBuilderAPI_MakeFace flat(wire, true);
            if (flat.IsDone()) {
                return CheckedSurface(flat.Face(), "The loop crosses itself");
            }
        }
        BRepOffsetAPI_MakeFilling filling;
        for (const auto& own : sides.value) {
            if (tangent) {
                filling.Add(own[0].edge, own[0].face, GeomAbs_G1);
            } else {
                filling.Add(own[0].edge, GeomAbs_C0);
            }
        }
        const char* failure = tangent ? "No smooth patch fits here. Try it without the smooth transition"
                                      : "No patch fits into these edges";
        filling.Build();
        // The filling only comes close to what it was asked for, and says by how much it missed.
        if (!filling.IsDone() || filling.G0Error() > 0.01 || (tangent && filling.G1Error() > 2.0 * kDegree)) {
            return Out::Failure(failure);
        }
        return CheckedSurface(filling.Shape(), failure);
    });
}

Result<Shape> TrimWith(const Shape& surface, const Shape& tool, bool otherSide) {
    return Guarded("The surface could not be trimmed", [&]() -> Out {
        const TopoDS_Shape& whole = UnwrapShape(surface);
        const TopoDS_Shape& cutter = UnwrapShape(tool);
        if (surface.IsNull() || tool.IsNull() || HasSolid(whole)) {
            return Out::Failure("Trim works on surfaces. Select a surface body");
        }
        const char* noTouch = "The cutting tool does not touch the surface";
        const double area = AreaOf(whole);
        TopoDS_Shape kept;
        if (HasSolid(cutter)) {
            const auto cut = KernelAdapter::Boolean(surface, tool, otherSide ? BooleanOp::Common : BooleanOp::Cut);
            if (!cut) {
                return Out::Failure(otherSide ? noTouch : "The cutting tool covers the whole surface, so nothing would be left");
            }
            kept = UnwrapShape(cut.value);
        } else {
            const ShapeMap pieces = SubShapes(Pieces(whole, cutter), TopAbs_FACE);
            std::vector<TopoDS_Shape> chosen;
            for (int i = 1; i <= pieces.Extent(); ++i) {
                const auto inside = PointIn(TopoDS::Face(pieces(i)));
                const auto height = inside ? HeightOver(*inside, cutter) : std::nullopt;
                if (!height) {
                    return Out::Failure("The cutting surface must cross the whole surface");
                }
                if ((*height > 0.0) != otherSide) {
                    chosen.push_back(pieces(i));
                }
            }
            kept = Sewn(chosen);
        }
        const double left = kept.IsNull() ? 0.0 : AreaOf(kept);
        if (left < 1.0e-6) {
            return Out::Failure("The cutting tool covers the whole surface, so nothing would be left");
        }
        if (left > area - 1.0e-6) {
            return Out::Failure(noTouch);
        }
        return CheckedSurface(kept, "The surface could not be trimmed");
    });
}

Result<Divided> DivideSurface(const Shape& surface, const Shape& solid) {
    using Both = Result<Divided>;
    return Guarded("The surface could not be divided", [&]() -> Both {
        if (surface.IsNull() || solid.IsNull() || !HasSolid(UnwrapShape(solid))) {
            return Both::Failure("The surface could not be divided");
        }
        const double whole = AreaOf(UnwrapShape(surface));
        const auto part = [&](auto&& cut) {
            NCollection_List<TopoDS_Shape> faces;
            NCollection_List<TopoDS_Shape> tools;
            faces.Append(UnwrapShape(surface));
            tools.Append(UnwrapShape(solid));
            cut.SetArguments(faces);
            cut.SetTools(tools);
            cut.Build();
            if (!cut.IsDone()) {
                return std::optional<TopoDS_Shape>();
            }
            const TopoDS_Shape left = cut.Shape();
            const bool isSome = !left.IsNull() && AreaOf(left) > 1.0e-6 * whole;
            return std::optional<TopoDS_Shape>(isSome ? left : TopoDS_Shape());
        };
        const auto inside = part(BRepAlgoAPI_Common());
        const auto outside = part(BRepAlgoAPI_Cut());
        const auto sum = [](const auto& s) { return s && !s->IsNull() ? AreaOf(*s) : 0.0; };
        if (!inside || !outside || std::abs(sum(inside) + sum(outside) - whole) > 1.0e-3 * whole) {
            return Both::Failure("The surface could not be divided");
        }
        const auto wrapped = [](const TopoDS_Shape& s) { return s.IsNull() ? Shape() : WrapShape(s); };
        return Both::Success({wrapped(*inside), wrapped(*outside)});
    });
}

Result<Shape> ReplaceFaceWith(const Shape& solid, int face, const Shape& surface) {
    return Guarded("The face could not be replaced", [&]() -> Out {
        const TopoDS_Shape& body = UnwrapShape(solid);
        const TopoDS_Shape& target = UnwrapShape(surface);
        const ShapeMap faces = SubShapes(body, TopAbs_FACE);
        if (!HasSolid(body) || face < 0 || face >= faces.Extent()) {
            return Out::Failure("Select a face of a solid");
        }
        const TopoDS_Face old = TopoDS::Face(faces(face + 1));
        const BRepAdaptor_Surface plane(old);
        if (plane.GetType() != GeomAbs_Plane) {
            return Out::Failure("Select a flat face");
        }
        if (target.IsNull() || HasSolid(target)) {
            return Out::Failure("Select a surface body as the new face");
        }
        gp_Dir out = plane.Plane().Axis().Direction();
        const auto start = PointIn(old);
        if (!start) {
            return Out::Failure("The face is too small");
        }
        if ((old.Orientation() == TopAbs_REVERSED) == plane.Plane().Direct()) {
            out.Reverse();
        }
        // The solid grows past the surface first, and then loses what lies beyond it.
        Bnd_Box both;
        BRepBndLib::Add(body, both);
        BRepBndLib::Add(target, both);
        const double length = 2.0 * std::sqrt(both.SquareExtent()) + 1.0;
        const TopoDS_Shape prism = BRepPrimAPI_MakePrism(CopyOf(old), gp_Vec(out) * length).Shape();
        const auto longer = KernelAdapter::Boolean(solid, WrapShape(prism), BooleanOp::Fuse);
        if (!longer) {
            return longer;
        }
        const char* tooSmall = "The surface must reach past the solid on all sides of the face";
        const ShapeMap pieces = SubShapes(Pieces(UnwrapShape(longer.value), target), TopAbs_SOLID);
        const gp_Pnt end = start->Translated(gp_Vec(out) * (length * 0.999));
        std::vector<Shape> kept;
        bool lost = false;
        for (int i = 1; i <= pieces.Extent(); ++i) {
            const BRepExtrema_DistShapeShape reach(BRepBuilderAPI_MakeVertex(end).Vertex(), pieces(i));
            if (reach.IsDone() && reach.Value() < 1.0e-6) {
                lost = true;
            } else {
                kept.push_back(WrapShape(pieces(i)));
            }
        }
        if (!lost || kept.empty()) {
            return Out::Failure(tooSmall);
        }
        if (kept.size() != 1) {
            return Out::Failure("The solid would fall apart");
        }
        return CheckedSurface(UnwrapShape(kept.front()), "The face could not be replaced");
    });
}

} // namespace spark3d::kernel
