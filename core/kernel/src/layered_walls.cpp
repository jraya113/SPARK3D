#include "layered_walls.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"

#include <BOPTools_AlgoTools3D.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Surface.hxx>
#include <IntTools_Context.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopAbs_State.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax1.hxx>
#include <gp_Circ.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::kernel::detail {

namespace {

constexpr double kSmooth = 0.02; // Radians, about one degree
constexpr int kMostFaces = 80;   // More take too long
constexpr int kManyFaces = 20;   // Worth the work of several processor cores

using FacesOfEdges = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;

/// One side of an edge.
struct Beside {
    gp_Vec normal; // Out of the body
    gp_Vec into;   // Along the face, away from the edge
};

/// How two faces meet at a place on their edge.
struct Corner {
    gp_Pnt at;
    gp_Vec along;
    Beside first;
    Beside second;
    [[nodiscard]] bool IsSmooth() const { return first.normal.Angle(second.normal) < kSmooth; }
    [[nodiscard]] bool IsInside() const { return second.into.Dot(first.normal) > 0.0; }
};

std::optional<Beside> SideOf(const TopoDS_Edge& edge, const TopoDS_Face& face, double parameter, const gp_Vec& along) {
    double first = 0.0;
    double last = 0.0;
    const auto curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
    if (curve.IsNull()) {
        return std::nullopt;
    }
    const gp_Pnt2d at = curve->Value(parameter);
    gp_Pnt point;
    gp_Vec u;
    gp_Vec v;
    BRepAdaptor_Surface(face, false).D1(at.X(), at.Y(), point, u, v);
    gp_Vec normal = u.Crossed(v);
    if (normal.Magnitude() < gp::Resolution()) {
        return std::nullopt;
    }
    normal.Normalize();
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    for (TopExp_Explorer border(face, TopAbs_EDGE); border.More(); border.Next()) {
        if (border.Current().IsSame(edge)) {
            const gp_Vec into = normal.Crossed(along);
            return Beside{normal, border.Current().Orientation() == TopAbs_REVERSED ? into.Reversed() : into};
        }
    }
    return std::nullopt;
}

/// `where` goes from 0 at the start of the edge to 1 at its end.
std::optional<Corner> CornerAt(const TopoDS_Shape& edge, const ShapeList& faces, double where) {
    const TopoDS_Edge forward = TopoDS::Edge(edge.Oriented(TopAbs_FORWARD));
    const BRepAdaptor_Curve curve(forward);
    const double parameter = curve.FirstParameter() + where * (curve.LastParameter() - curve.FirstParameter());
    Corner out;
    curve.D1(parameter, out.at, out.along);
    if (out.along.Magnitude() < gp::Resolution()) {
        return std::nullopt;
    }
    out.along.Normalize();
    const auto first = SideOf(forward, TopoDS::Face(faces.First()), parameter, out.along);
    const auto second = SideOf(forward, TopoDS::Face(faces.Last()), parameter, out.along);
    if (!first || !second) {
        return std::nullopt;
    }
    out.first = *first;
    out.second = *second;
    return out;
}

TopoDS_Shape FacingOutwards(TopoDS_Shape solid) {
    if (!solid.IsNull() && VolumeOf(solid) < 0.0) {
        solid.Reverse();
    }
    return solid;
}

std::optional<gp_Ax1> AxisOf(const BRepAdaptor_Surface& surface) {
    switch (surface.GetType()) {
    case GeomAbs_Sphere:
        return surface.Sphere().Position().Axis();
    case GeomAbs_Torus:
        return surface.Torus().Axis();
    case GeomAbs_SurfaceOfRevolution:
        return surface.AxeOfRevolution();
    default:
        return std::nullopt;
    }
}

/// Closes the outline of a layer from `outer` to `inner`. The two sides of a pointed top leave a small gap at the axis.
void AddEnd(BRepBuilderAPI_MakeWire& border, const gp_Pnt& outer, const gp_Pnt& inner, const gp_Ax1& axis, double thickness) {
    const gp_Lin middle(axis);
    if (middle.Distance(outer) > kEps || middle.Distance(inner) < 1.0e-6) {
        border.Add(BRepBuilderAPI_MakeEdge(outer, inner).Edge());
        return;
    }
    gp_Vec along(axis.Direction());
    if (along.Dot(gp_Vec(outer, inner)) < 0.0) {
        along.Reverse();
    }
    const gp_Pnt deepest = outer.Translated(along * thickness);
    border.Add(BRepBuilderAPI_MakeEdge(outer, deepest).Edge());
    border.Add(BRepBuilderAPI_MakeEdge(deepest, inner).Edge());
}

/// Whether a layer is on the side of the face where the body is.
bool LiesBehind(const TopoDS_Shape& layer, const TopoDS_Face& face, double thickness) {
    gp_Pnt at;
    gp_Pnt2d onSurface;
    if (BOPTools_AlgoTools3D::PointInFace(face, at, onSurface, new IntTools_Context) != 0) {
        return false;
    }
    gp_Vec u;
    gp_Vec v;
    BRepAdaptor_Surface(face).D1(onSurface.X(), onSurface.Y(), at, u, v);
    gp_Vec inwards = face.Orientation() == TopAbs_REVERSED ? u.Crossed(v) : v.Crossed(u);
    if (inwards.Magnitude() < gp::Resolution()) {
        return false;
    }
    const gp_Pnt middle = at.Translated(inwards.Normalized() * (0.5 * thickness));
    return BRepClass3d_SolidClassifier(layer, middle, 1.0e-7).State() == TopAbs_IN;
}

/// A layer turned around an axis. The library cannot thicken a face that closes in a point on it, like the top of a dome.
/// Where such a face has notches, the layer goes on above them. That takes nothing more away, because whatever is nearer to
/// the missing piece than the thickness is also that near to the sides of the notch.
TopoDS_Shape TurnedLayer(const TopoDS_Face& face, double thickness) {
    const auto axis = AxisOf(BRepAdaptor_Surface(face));
    double u1 = 0.0;
    double u2 = 0.0;
    double v1 = 0.0;
    double v2 = 0.0;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    if (!axis) {
        return {};
    }
    const auto line = Handle(Geom_Circle)::DownCast(BRep_Tool::Surface(face)->UIso(u1));
    gp_Pnt middle;
    gp_Vec u;
    gp_Vec v;
    BRepAdaptor_Surface(face).D1(u1, 0.5 * (v1 + v2), middle, u, v);
    if (line.IsNull()) {
        return {};
    }
    const gp_Vec outwards = face.Orientation() == TopAbs_REVERSED ? v.Crossed(u) : u.Crossed(v);
    gp_Circ inner = line->Circ();
    const bool isDome = outwards.Dot(gp_Vec(inner.Location(), middle)) > 0.0;
    const double radius = inner.Radius() + (isDome ? -thickness : thickness);
    if (radius < kEps) {
        return {};
    }
    inner.SetRadius(radius);
    const TopoDS_Edge side = BRepBuilderAPI_MakeEdge(line->Circ(), v1, v2).Edge();
    const TopoDS_Edge otherSide = BRepBuilderAPI_MakeEdge(inner, v1, v2).Edge();
    BRepBuilderAPI_MakeWire border(side);
    AddEnd(border, ElCLib::Value(v2, line->Circ()), ElCLib::Value(v2, inner), *axis, thickness);
    border.Add(otherSide);
    AddEnd(border, ElCLib::Value(v1, line->Circ()), ElCLib::Value(v1, inner), *axis, thickness);
    if (!border.IsDone()) {
        return {};
    }
    const TopoDS_Face profile = BRepBuilderAPI_MakeFace(border.Wire(), true).Face();
    if (u2 - u1 > 2.0 * std::numbers::pi - 1.0e-6) {
        return FacingOutwards(BRepPrimAPI_MakeRevol(profile, *axis).Shape());
    }
    for (const gp_Ax1& way : {*axis, axis->Reversed()}) {
        const TopoDS_Shape layer = FacingOutwards(BRepPrimAPI_MakeRevol(profile, way, u2 - u1).Shape());
        if (LiesBehind(layer, face, thickness)) {
            return layer;
        }
    }
    return {};
}

TopoDS_Shape LayerOf(const TopoDS_Face& face, double thickness) {
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() == GeomAbs_Plane) {
        const gp_Pln plane = surface.Plane();
        gp_Vec normal = gp_Vec(plane.XAxis().Direction()).Crossed(gp_Vec(plane.YAxis().Direction()));
        if (face.Orientation() == TopAbs_REVERSED) {
            normal.Reverse();
        }
        return FacingOutwards(BRepPrimAPI_MakePrism(face, normal * -thickness, true).Shape());
    }
    TopoDS_Shell alone;
    BRep_Builder shells;
    shells.MakeShell(alone);
    shells.Add(alone, face);
    // The library thickens some cones to the wrong side.
    for (const double way : {-thickness, thickness}) {
        const auto thick = KernelAdapter::ThickenSurface(WrapShape(alone), way);
        if (thick && LiesBehind(UnwrapShape(thick.value), face, thickness)) {
            return UnwrapShape(thick.value);
        }
    }
    return TurnedLayer(face, thickness);
}

/// Fills the gap between two layers with a slice of a round bar along their edge. `from` and `to` are directions across
/// the edge at its start.
TopoDS_Shape FillingAlong(const TopoDS_Shape& edge, const Corner& start, const gp_Vec& from, const gp_Vec& to, double radius) {
    const gp_Pnt a = start.at.Translated(from * radius);
    const gp_Pnt b = start.at.Translated(to * radius);
    const gp_Pnt middle = start.at.Translated((from + to).Normalized() * radius);
    const GC_MakeArcOfCircle arc(a, middle, b);
    if (!arc.IsDone()) {
        return {};
    }
    BRepBuilderAPI_MakeWire slice(
        BRepBuilderAPI_MakeEdge(start.at, a).Edge(), BRepBuilderAPI_MakeEdge(arc.Value()).Edge(), BRepBuilderAPI_MakeEdge(b, start.at).Edge());
    const TopoDS_Face profile = BRepBuilderAPI_MakeFace(slice.Wire(), true).Face();
    const BRepAdaptor_Curve curve(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)));
    const double length = curve.LastParameter() - curve.FirstParameter();
    if (curve.GetType() == GeomAbs_Line) {
        return FacingOutwards(BRepPrimAPI_MakePrism(profile, start.along * length).Shape());
    }
    if (curve.GetType() == GeomAbs_Circle) {
        return FacingOutwards(BRepPrimAPI_MakeRevol(profile, curve.Circle().Axis(), length).Shape());
    }
    return {};
}

TopoDS_Shape Cut(const TopoDS_Shape& body, const ShapeList& tools, TimeLimit& limit) {
    ShapeList bodies;
    bodies.Append(body);
    BRepAlgoAPI_Cut cut;
    cut.SetArguments(bodies);
    cut.SetTools(tools);
    cut.SetRunParallel(HasFaces(body, kManyFaces));
    cut.Build(limit.Range());
    return cut.IsDone() && !limit.IsOver() ? cut.Shape() : TopoDS_Shape();
}

/// The pieces that one body is joined from.
class Pieces {
public:
    [[nodiscard]] bool Add(const TopoDS_Shape& piece) {
        if (piece.IsNull() || !IsValidTopology(piece, false)) {
            return false;
        }
        pieces_.Append(piece);
        return true;
    }

    /// What is left of `body` without the pieces. Joining them first loses some.
    [[nodiscard]] TopoDS_Shape CutFrom(const TopoDS_Shape& body, CutOrder order, TimeLimit& limit) const {
        if (order == CutOrder::AllAtOnce) {
            return Cut(WorkingCopy(body), pieces_, limit);
        }
        TopoDS_Shape left = WorkingCopy(body);
        for (const TopoDS_Shape& piece : pieces_) {
            ShapeList one;
            one.Append(piece);
            left = left.IsNull() ? left : Cut(left, one, limit);
        }
        return left;
    }

private:
    ShapeList pieces_;
};

/// The layers leave a gap at inside corners, and at open faces that lean outwards.
bool FillAt(const TopoDS_Shape& edge, const ShapeList& faces, const ShapeMap& open, double thickness, Pieces& pieces, ShapeMap& corners) {
    const int openSides = (open.Contains(faces.First()) ? 1 : 0) + (open.Contains(faces.Last()) ? 1 : 0);
    if (openSides == 2 || faces.Extent() != 2 || BRep_Tool::Degenerated(TopoDS::Edge(edge)) || faces.First().IsSame(faces.Last())) {
        return true;
    }
    const auto start = CornerAt(edge, faces, 0.0);
    const auto end = CornerAt(edge, faces, 1.0);
    if (!start || !end) {
        return false;
    }
    if (start->IsSmooth() && end->IsSmooth()) {
        return true;
    }
    gp_Vec from = start->first.normal.Reversed();
    gp_Vec to = start->second.normal.Reversed();
    if (openSides == 1) {
        const bool firstIsOpen = open.Contains(faces.First());
        const Beside& opened = firstIsOpen ? start->first : start->second;
        const Beside& kept = firstIsOpen ? start->second : start->first;
        from = kept.normal.Reversed();
        to = opened.into;
        if (start->IsInside() || to.Dot(kept.into) >= -kSmooth) {
            return true; // The layer covers the whole corner, or ends in the plane of the open face
        }
    } else if (!start->IsInside()) {
        return true;
    }
    if (std::abs(start->first.normal.Angle(start->second.normal) - end->first.normal.Angle(end->second.normal)) > 1.0e-4) {
        return false;
    }
    if (openSides == 0) {
        for (TopExp_Explorer corner(edge, TopAbs_VERTEX); corner.More(); corner.Next()) {
            corners.Add(corner.Current());
        }
    }
    return pieces.Add(FillingAlong(edge, *start, from, to, thickness));
}

/// Where several inside corners meet, a ball fills what is left. An open face would show it.
bool FillCorners(const TopoDS_Shape& body, const ShapeMap& open, const ShapeMap& corners, double thickness, Pieces& pieces) {
    FacesOfEdges around;
    TopExp::MapShapesAndAncestors(body, TopAbs_VERTEX, TopAbs_FACE, around);
    for (int i = 1; i <= corners.Extent(); ++i) {
        bool isAtOpening = false;
        for (const TopoDS_Shape& face : around.FindFromKey(corners(i))) {
            isAtOpening = isAtOpening || open.Contains(face);
        }
        if (!isAtOpening && !pieces.Add(BRepPrimAPI_MakeSphere(BRep_Tool::Pnt(TopoDS::Vertex(corners(i))), thickness).Shape())) {
            return false;
        }
    }
    return true;
}

/// Whether the face bulges out with a radius below the thickness, as a small rounding does. The layers of its neighbours reach
/// further in than its own, so it needs none.
bool IsTightlyRounded(const TopoDS_Face& face, double thickness) {
    gp_Pnt at;
    gp_Pnt2d place;
    if (BOPTools_AlgoTools3D::PointInFace(face, at, place, new IntTools_Context) != 0) {
        return false;
    }
    const BRepAdaptor_Surface surface(face);
    BRepLProp_SLProps bend(surface, place.X(), place.Y(), 2, 1.0e-7);
    if (!bend.IsCurvatureDefined()) {
        return false;
    }
    const double outwards = face.Orientation() == TopAbs_REVERSED ? 1.0 : -1.0;
    return outwards * (outwards > 0.0 ? bend.MaxCurvature() : bend.MinCurvature()) * thickness > 1.0 - 1.0e-3;
}

/// The space inside the walls.
TopoDS_Shape InsideOf(const TopoDS_Shape& body, const ShapeMap& open, double thickness, CutOrder order, TimeLimit& limit) {
    Pieces pieces;
    const ShapeMap faces = SubShapes(body, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        if (!open.Contains(face) && !IsTightlyRounded(face, thickness) && !pieces.Add(LayerOf(face, thickness))) {
            return {};
        }
    }
    FacesOfEdges edges;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, edges);
    ShapeMap corners;
    for (int i = 1; i <= edges.Extent(); ++i) {
        if (!FillAt(edges.FindKey(i), edges(i), open, thickness, pieces, corners)) {
            return {};
        }
    }
    return FillCorners(body, open, corners, thickness, pieces) ? pieces.CutFrom(body, order, limit) : TopoDS_Shape();
}

/// The seam of a round layer can stay behind as a line inside a flat face.
TopoDS_Shape WithoutLooseLines(const TopoDS_Shape& walls, TopologyTracker& tracker) {
    const Handle(BRepTools_ReShape) lines = new BRepTools_ReShape;
    bool any = false;
    for (TopExp_Explorer edge(walls, TopAbs_EDGE); edge.More(); edge.Next()) {
        if (edge.Current().Orientation() == TopAbs_INTERNAL) {
            lines->Remove(edge.Current());
            any = true;
        }
    }
    if (!any) {
        return walls;
    }
    const TopoDS_Shape clean = lines->Apply(walls);
    if (!IsValidTopology(clean)) {
        return walls;
    }
    tracker.Apply(*lines->History());
    return clean;
}

} // namespace

TopoDS_Shape LayeredWalls(
    const TopoDS_Shape& body, const ShapeMap& open, double thickness, CutOrder order, TopologyTracker& tracker, TimeLimit& limit) {
    if (HasFaces(body, kMostFaces)) {
        return {};
    }
    try {
        TopoDS_Shape walls;
        GuardLibrary([&] {
            const TopoDS_Shape inside = InsideOf(body, open, thickness, order, limit);
            if (!inside.IsNull() && IsValidTopology(inside, false) && VolumeOf(inside) > 0.0) {
                walls = RunBoolean<BRepAlgoAPI_Cut>(body, inside, &tracker);
            }
        });
        if (walls.IsNull() || CountSolids(walls) != 1) {
            return walls;
        }
        walls = WithoutLooseLines(UnifyFaces(walls, tracker), tracker);
        return TopExp_Explorer(walls, TopAbs_SOLID).Current();
    } catch (const Standard_Failure&) {
        return {};
    }
}

} // namespace spark3d::kernel::detail
