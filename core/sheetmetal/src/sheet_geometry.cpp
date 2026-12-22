#include "sheet_geometry.hpp"

#include <BOPTools_AlgoTools3D.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepIntCurveSurface_Inter.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_Surface.hxx>
#include <IntTools_Context.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::sheetmetal {

namespace {

std::optional<gp_Dir> NormalAtParameters(const TopoDS_Face& face, double u, double v) {
    GeomLProp_SLProps properties(BRep_Tool::Surface(face), u, v, 1, 1.0e-9);
    if (!properties.IsNormalDefined()) {
        return std::nullopt;
    }
    gp_Dir normal = properties.Normal();
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    return normal;
}

} // namespace

ShapeMap SubShapes(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    ShapeMap map;
    if (!shape.IsNull()) {
        TopExp::MapShapes(shape, type, map);
    }
    return map;
}

TopoDS_Solid OnlySolid(const TopoDS_Shape& shape) {
    const ShapeMap solids = SubShapes(shape, TopAbs_SOLID);
    return solids.Extent() == 1 ? TopoDS::Solid(solids(1)) : TopoDS_Solid();
}

std::optional<SurfacePoint> PointInside(const TopoDS_Face& face) {
    gp_Pnt point;
    gp_Pnt2d parameters;
    const Handle(IntTools_Context) context = new IntTools_Context;
    if (BOPTools_AlgoTools3D::PointInFace(face, point, parameters, context) != 0) {
        return std::nullopt;
    }
    const auto normal = NormalAtParameters(face, parameters.X(), parameters.Y());
    return normal ? std::optional(SurfacePoint{point, *normal}) : std::nullopt;
}

std::optional<gp_Dir> NormalAt(const TopoDS_Face& face, const gp_Pnt& point) {
    double u1 = 0.0;
    double u2 = 0.0;
    double v1 = 0.0;
    double v2 = 0.0;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    const GeomAPI_ProjectPointOnSurf projection(point, BRep_Tool::Surface(face), u1, u2, v1, v2);
    if (projection.NbPoints() == 0) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    projection.LowerDistanceParameters(u, v);
    return NormalAtParameters(face, u, v);
}

double MaterialDepth(const TopoDS_Shape& solid, const gp_Pnt& point, const gp_Dir& direction) {
    double nearest = std::numeric_limits<double>::max();
    BRepIntCurveSurface_Inter hits;
    for (hits.Init(solid, gp_Lin(point, direction), 1.0e-7); hits.More(); hits.Next()) {
        if (hits.W() > kLengthTolerance) {
            nearest = std::min(nearest, hits.W());
        }
    }
    return nearest == std::numeric_limits<double>::max() ? 0.0 : nearest;
}

kernel::TopologyHistory TraceMoved(
    const TopoDS_Shape& before, const TopoDS_Shape& after, const std::vector<gp_Trsf>& moves) {
    struct Part {
        TopoDS_Shape shape;
        Bnd_Box box;
    };
    const auto parts = [](const ShapeMap& map) {
        std::vector<Part> list;
        for (int i = 1; i <= map.Extent(); ++i) {
            Part part{map(i), {}};
            BRepBndLib::Add(part.shape, part.box);
            part.box.Enlarge(kLengthTolerance);
            list.push_back(std::move(part));
        }
        return list;
    };
    const auto lies = [](const gp_Pnt& point, const Part& part) {
        if (part.box.IsOut(point)) {
            return false;
        }
        const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(point).Vertex(), part.shape);
        return distance.IsDone() && distance.Value() < kLengthTolerance;
    };

    kernel::TopologyHistory history;
    const auto oldFaces = parts(SubShapes(before, TopAbs_FACE));
    const ShapeMap newFaces = SubShapes(after, TopAbs_FACE);
    history.faces.resize(oldFaces.size());
    for (int i = 1; i <= newFaces.Extent(); ++i) {
        const auto inside = PointInside(TopoDS::Face(newFaces(i)));
        bool found = !inside;
        for (std::size_t m = 0; m < moves.size() && !found; ++m) {
            const gp_Trsf back = moves[m].Inverted();
            const gp_Pnt point = inside->point.Transformed(back);
            const gp_Dir normal = inside->normal.Transformed(back);
            for (std::size_t f = 0; f < oldFaces.size() && !found; ++f) {
                if (!lies(point, oldFaces[f])) {
                    continue;
                }
                const auto was = NormalAt(TopoDS::Face(oldFaces[f].shape), point);
                if (was && was->Angle(normal) < 0.01) {
                    history.faces[f].push_back(i - 1);
                    found = true;
                }
            }
        }
    }

    const auto oldEdges = parts(SubShapes(before, TopAbs_EDGE));
    const ShapeMap newEdges = SubShapes(after, TopAbs_EDGE);
    history.edges.resize(oldEdges.size());
    for (int i = 1; i <= newEdges.Extent(); ++i) {
        const TopoDS_Edge& edge = TopoDS::Edge(newEdges(i));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        const auto at = [&](double part) {
            return curve.Value(curve.FirstParameter() + part * (curve.LastParameter() - curve.FirstParameter()));
        };
        bool found = false;
        for (std::size_t m = 0; m < moves.size() && !found; ++m) {
            const gp_Trsf back = moves[m].Inverted();
            for (std::size_t e = 0; e < oldEdges.size() && !found; ++e) {
                if (lies(at(0.5).Transformed(back), oldEdges[e]) && lies(at(0.2).Transformed(back), oldEdges[e])) {
                    history.edges[e].push_back(i - 1);
                    found = true;
                }
            }
        }
    }
    return history;
}

void AddTraces(kernel::TopologyHistory& history, const TopoDS_Shape& after, const std::vector<FaceTrace>& traces) {
    const ShapeMap faces = SubShapes(after, TopAbs_FACE);
    for (const auto& trace : traces) {
        const TopoDS_Vertex at = BRepBuilderAPI_MakeVertex(trace.after.point).Vertex();
        for (int i = 1; i <= faces.Extent(); ++i) {
            const BRepExtrema_DistShapeShape distance(at, faces(i));
            const auto normal = NormalAt(TopoDS::Face(faces(i)), trace.after.point);
            if (!distance.IsDone() || distance.Value() > kLengthTolerance || !normal ||
                normal->Angle(trace.after.normal) > 0.01) {
                continue;
            }
            auto& went = history.faces[static_cast<std::size_t>(trace.before)];
            if (std::find(went.begin(), went.end(), i - 1) == went.end()) {
                went.push_back(i - 1);
            }
            break;
        }
    }
}

TopoDS_Shape JoinAll(const std::vector<TopoDS_Shape>& shapes) {
    NCollection_List<TopoDS_Shape> first;
    NCollection_List<TopoDS_Shape> others;
    for (const auto& shape : shapes) {
        if (!shape.IsNull()) {
            (first.IsEmpty() ? first : others).Append(shape);
        }
    }
    if (others.IsEmpty()) {
        return first.IsEmpty() ? TopoDS_Shape() : first.First();
    }
    // All at once: one after the other takes several times longer.
    BRepAlgoAPI_Fuse fuse;
    fuse.SetArguments(first);
    fuse.SetTools(others);
    fuse.Build();
    return fuse.IsDone() ? fuse.Shape() : TopoDS_Shape();
}

TopoDS_Shape CutAway(const TopoDS_Shape& shape, const TopoDS_Shape& tool) {
    if (shape.IsNull() || tool.IsNull()) {
        return shape;
    }
    BRepAlgoAPI_Cut cut(shape, tool);
    return cut.IsDone() ? cut.Shape() : TopoDS_Shape();
}

TopoDS_Shape Overlap(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    BRepAlgoAPI_Common common(a, b);
    return common.IsDone() ? common.Shape() : TopoDS_Shape();
}

TopoDS_Shape HalfSpace(const gp_Pnt& point, const gp_Dir& normal, double size) {
    const TopoDS_Face face = BRepBuilderAPI_MakeFace(gp_Pln(point, normal), -size, size, -size, size).Face();
    return BRepPrimAPI_MakePrism(face, gp_Vec(normal) * size).Shape();
}

double ReachOf(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    return box.IsVoid() ? 1.0 : 2.0 * std::sqrt(box.SquareExtent()) + 1.0;
}

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return std::abs(properties.Mass());
}

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::VolumeProperties(shape, properties);
    return std::abs(properties.Mass());
}

} // namespace spark3d::sheetmetal
