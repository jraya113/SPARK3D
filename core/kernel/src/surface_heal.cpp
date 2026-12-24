#include "spark3d/kernel/surface_heal.hpp"

#include "occt_helpers.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepLib_FindSurface.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <NCollection_DataMap.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeAnalysis_CheckSmallFace.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeFix_FixSmallFace.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_ShapeTolerance.hxx>
#include <ShapeFix_Wireframe.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kFinest = 1.0e-4; // The first gap that sewing tries, in mm

using FacesOfEdges = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

FacesOfEdges FacesAt(const TopoDS_Shape& shape) {
    FacesOfEdges faces;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, faces);
    return faces;
}

/// An edge where a surface ends. A seam closes its own face, and a pole has no length.
bool IsOpen(const TopoDS_Edge& edge, const NCollection_List<TopoDS_Shape>& faces) {
    return faces.Size() == 1 && !BRep_Tool::Degenerated(edge) && !BRep_Tool::IsClosed(edge, TopoDS::Face(faces.First()));
}

int OpenEdges(const TopoDS_Shape& shape) {
    const auto faces = FacesAt(shape);
    int count = 0;
    for (int i = 1; i <= faces.Extent(); ++i) {
        count += IsOpen(TopoDS::Edge(faces.FindKey(i)), faces(i)) ? 1 : 0;
    }
    return count;
}

double LengthOf(const TopoDS_Edge& edge) {
    return BRep_Tool::Degenerated(edge) ? 0.0 : GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(edge));
}

void AddLine(std::vector<Vec3>& line, const TopoDS_Edge& edge) {
    constexpr int kSteps = 16;
    const BRepAdaptor_Curve curve(edge);
    for (int i = 0; i <= kSteps; ++i) {
        const gp_Pnt p = curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / kSteps);
        line.push_back({p.X(), p.Y(), p.Z()});
    }
}

/// The longest edge stands for a face in the view, as a line can't jump from edge to edge.
Fault FaultOf(FaultKind kind, int body, int faceIndex, const TopoDS_Shape& face) {
    Fault fault{kind, body, faceIndex, 0.0, {}};
    double longest = 0.0;
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        const auto& edge = TopoDS::Edge(it.Current());
        const double length = LengthOf(edge);
        fault.size += length;
        if (length > longest) {
            longest = length;
            fault.line.clear();
            AddLine(fault.line, edge);
        }
    }
    return fault;
}

bool IsSliver(const TopoDS_Face& face, double small) {
    ShapeAnalysis_CheckSmallFace check;
    check.SetTolerance(small);
    TopoDS_Edge one;
    TopoDS_Edge other;
    return check.CheckSpotFace(face, small) || check.CheckStripFace(face, one, other, small);
}

/// The edges where more than two sides of solids meet. Solids that share a face are held by it, and not by its edges.
ShapeMap LineTouches(const TopoDS_Shape& shape) {
    NCollection_DataMap<TopoDS_Shape, int, TopTools_ShapeMapHasher> uses;
    ShapeMap found;
    ShapeMap faces;
    ShapeMap held;
    for (TopExp_Explorer solid(shape, TopAbs_SOLID); solid.More(); solid.Next()) {
        for (TopExp_Explorer face(solid.Current(), TopAbs_FACE); face.More(); face.Next()) {
            if (!faces.Add(face.Current())) {
                TopExp::MapShapes(face.Current(), TopAbs_EDGE, held);
            }
            for (TopExp_Explorer at(face.Current(), TopAbs_EDGE); at.More(); at.Next()) {
                const TopoDS_Shape& edge = at.Current();
                if (BRep_Tool::Degenerated(TopoDS::Edge(edge)) || edge.Orientation() == TopAbs_INTERNAL || edge.Orientation() == TopAbs_EXTERNAL) {
                    continue;
                }
                if (int* count = uses.ChangeSeek(edge); !count) {
                    uses.Bind(edge, 1);
                } else if (++*count > 2) {
                    found.Add(edge);
                }
            }
        }
    }
    for (int i = 1; i <= held.Extent(); ++i) {
        found.RemoveKey(held(i));
    }
    return found;
}

/// Whether a round face and a flat or round one touch along a line when both go on without end. A hole that
/// just reaches the side of its part leaves no wall there.
bool CanTouch(const BRepAdaptor_Surface& one, const BRepAdaptor_Surface& other) {
    constexpr double kAngle = 1.0e-6;
    constexpr double kNear = 1.0e-5;
    if (one.GetType() != GeomAbs_Cylinder) {
        return other.GetType() == GeomAbs_Cylinder && CanTouch(other, one);
    }
    const gp_Ax1 axis = one.Cylinder().Axis();
    const double radius = one.Cylinder().Radius();
    if (other.GetType() == GeomAbs_Plane) {
        const gp_Pln plane = other.Plane();
        return plane.Axis().IsNormal(axis, kAngle) && std::abs(plane.Distance(axis.Location()) - radius) < kNear;
    }
    if (other.GetType() != GeomAbs_Cylinder || !other.Cylinder().Axis().IsParallel(axis, kAngle)) {
        return false;
    }
    const double apart = gp_Lin(axis).Distance(other.Cylinder().Axis().Location());
    const double second = other.Cylinder().Radius();
    return apart > kNear && (std::abs(apart - radius - second) < kNear || std::abs(apart - std::abs(radius - second)) < kNear);
}

/// The lines along which two faces of a solid touch without being neighbors there.
std::vector<TopoDS_Shape> EmptyWalls(const TopoDS_Shape& shape) {
    struct Side {
        TopoDS_Shape face;
        BRepAdaptor_Surface surface;
        Bnd_Box box;
        ShapeMap corners;
    };
    std::vector<TopoDS_Shape> found;
    for (TopExp_Explorer solid(shape, TopAbs_SOLID); solid.More(); solid.Next()) {
        std::vector<Side> sides;
        for (TopExp_Explorer at(solid.Current(), TopAbs_FACE); at.More(); at.Next()) {
            const auto& face = TopoDS::Face(at.Current());
            Side side{face, BRepAdaptor_Surface(face), {}, {}};
            if (side.surface.GetType() != GeomAbs_Cylinder && side.surface.GetType() != GeomAbs_Plane) {
                continue;
            }
            BRepBndLib::Add(face, side.box);
            TopExp::MapShapes(face, TopAbs_VERTEX, side.corners);
            sides.push_back(std::move(side));
        }
        for (std::size_t i = 0; i < sides.size(); ++i) {
            for (std::size_t k = i + 1; k < sides.size(); ++k) {
                const Side& a = sides[i];
                const Side& b = sides[k];
                if (a.box.IsOut(b.box) || !CanTouch(a.surface, b.surface)) {
                    continue;
                }
                bool isNeighbor = false;
                for (int c = 1; c <= a.corners.Extent() && !isNeighbor; ++c) {
                    isNeighbor = b.corners.Contains(a.corners(c));
                }
                if (isNeighbor) {
                    continue;
                }
                const BRepExtrema_DistShapeShape between(a.face, b.face);
                if (between.IsDone() && between.NbSolution() > 0 && between.Value() < 1.0e-5) {
                    found.push_back(a.surface.GetType() == GeomAbs_Cylinder ? a.face : b.face);
                }
            }
        }
    }
    return found;
}

void AddFaults(std::vector<Fault>& faults, const TopoDS_Shape& shape, int body, double small) {
    const auto edges = FacesAt(shape);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const auto& edge = TopoDS::Edge(edges.FindKey(i));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const double length = LengthOf(edge);
        const bool isSmall = length < small;
        if (isSmall || IsOpen(edge, edges(i))) {
            Fault fault{isSmall ? FaultKind::SmallEdge : FaultKind::OpenEdge, body, -1, length, {}};
            AddLine(fault.line, edge);
            faults.push_back(std::move(fault));
        }
    }
    const auto touches = LineTouches(shape);
    for (int i = 1; i <= touches.Extent(); ++i) {
        const auto& edge = TopoDS::Edge(touches(i));
        Fault fault{FaultKind::LineTouch, body, -1, LengthOf(edge), {}};
        AddLine(fault.line, edge);
        faults.push_back(std::move(fault));
    }
    const auto faces = SubShapes(shape, TopAbs_FACE);
    for (const auto& face : EmptyWalls(shape)) {
        faults.push_back(FaultOf(FaultKind::EmptyWall, body, faces.FindIndex(face) - 1, face));
    }
    for (int i = 1; i <= faces.Extent(); ++i) {
        const auto& face = TopoDS::Face(faces(i));
        if (small > 0.0 && IsSliver(face, small)) {
            faults.push_back(FaultOf(FaultKind::Sliver, body, i - 1, face));
        } else if (!BRepCheck_Analyzer(face).IsValid()) {
            faults.push_back(FaultOf(FaultKind::BadFace, body, i - 1, face));
        }
    }
}

TopoDS_Shape Sewn(const TopoDS_Shape& shape, double gap) {
    BRepBuilderAPI_Sewing sewing(gap);
    for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
        sewing.Add(it.Current());
    }
    sewing.Perform();
    return sewing.SewedShape();
}

/// Joins the faces with the smallest gap that leaves the fewest open edges.
std::pair<TopoDS_Shape, double> Closed(const TopoDS_Shape& shape, double widest) {
    TopoDS_Shape best;
    double used = 0.0;
    int fewest = 0;
    for (double gap = std::min(kFinest, widest);; gap = std::min(gap * 4.0, widest)) {
        const TopoDS_Shape sewn = Sewn(shape, gap);
        const int open = sewn.IsNull() ? 0 : OpenEdges(sewn);
        if (!sewn.IsNull() && (best.IsNull() || open < fewest)) {
            best = sewn;
            fewest = open;
            used = gap;
        }
        if ((!best.IsNull() && fewest == 0) || gap >= widest) {
            return {best, used};
        }
    }
}

/// The widest distance between two points of a wire.
double AcrossOf(const TopoDS_Shape& wire) {
    std::vector<Vec3> points;
    for (TopExp_Explorer it(wire, TopAbs_EDGE); it.More(); it.Next()) {
        AddLine(points, TopoDS::Edge(it.Current()));
    }
    double across = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        for (std::size_t k = i + 1; k < points.size(); ++k) {
            across = std::max(across, std::hypot(points[i].x - points[k].x, points[i].y - points[k].y, points[i].z - points[k].z));
        }
    }
    return across;
}

/// A face inside a closed wire. The wire may miss it by up to `gap`, as edges that were sewn only
/// meet about. Null when nothing fits.
TopoDS_Shape PatchIn(const TopoDS_Wire& wire, double gap) {
    const TopoDS_Wire border = TopoDS::Wire(BRepBuilderAPI_Copy(wire).Shape());
    BRepLib_FindSurface flat(border, gap, true);
    if (flat.Found()) {
        const gp_Pln plane = GeomAdaptor_Surface(flat.Surface()).Plane();
        ShapeFix_ShapeTolerance().LimitTolerance(border, std::max(flat.ToleranceReached(), 1.0e-7)); // It may lie off the plane by this
        const BRepBuilderAPI_MakeFace face(plane, border, true);
        if (face.IsDone()) {
            return face.Face();
        }
    }
    BRepOffsetAPI_MakeFilling filling;
    for (TopExp_Explorer it(border, TopAbs_EDGE); it.More(); it.Next()) {
        filling.Add(TopoDS::Edge(it.Current()), GeomAbs_C0);
    }
    filling.Build();
    // The filling only comes close to what it was asked for, and says by how much it missed.
    return filling.IsDone() && filling.G0Error() <= std::max(gap, 0.01) ? filling.Shape() : TopoDS_Shape();
}

/// The faces of `shape` with a patch in every closed loop of open edges that is not too large.
std::pair<TopoDS_Shape, int> Patched(const TopoDS_Shape& shape, double largest, double gap) {
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    builder.Add(all, shape);
    int count = 0;
    const ShapeAnalysis_FreeBounds bounds(shape);
    for (TopExp_Explorer wire(bounds.GetClosedWires(), TopAbs_WIRE); wire.More(); wire.Next()) {
        if (AcrossOf(wire.Current()) > largest) {
            continue;
        }
        if (const TopoDS_Shape patch = PatchIn(TopoDS::Wire(wire.Current()), gap); !patch.IsNull()) {
            builder.Add(all, patch);
            ++count;
        }
    }
    return {all, count};
}

/// A solid for every closed shell, and the open ones as they are.
std::pair<TopoDS_Shape, bool> Solids(const TopoDS_Shape& sewn) {
    std::vector<TopoDS_Shape> parts;
    bool allSolid = true;
    for (TopExp_Explorer it(sewn, TopAbs_SHELL); it.More(); it.Next()) {
        const auto& shell = TopoDS::Shell(it.Current());
        if (OpenEdges(shell) == 0) {
            BRepBuilderAPI_MakeSolid maker(shell);
            TopoDS_Solid solid = maker.Solid();
            BRepLib::OrientClosedSolid(solid);
            parts.push_back(solid);
        } else {
            parts.push_back(shell);
            allSolid = false;
        }
    }
    for (TopExp_Explorer it(sewn, TopAbs_FACE, TopAbs_SHELL); it.More(); it.Next()) {
        parts.push_back(it.Current());
        allSolid = false;
    }
    if (parts.size() == 1) {
        return {parts.front(), allSolid};
    }
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    for (const auto& part : parts) {
        builder.Add(all, part);
    }
    return {all, allSolid && !parts.empty()};
}

TopoDS_Shape Repaired(const TopoDS_Shape& shape, double widest) {
    ShapeFix_Shape fix(shape);
    fix.SetPrecision(1.0e-5);
    fix.SetMaxTolerance(widest);
    fix.Perform();
    return fix.Shape();
}

TopoDS_Shape WithoutSmall(TopoDS_Shape shape, double small) {
    ShapeFix_FixSmallFace faces;
    faces.Init(shape);
    faces.SetPrecision(small);
    faces.SetMaxTolerance(small);
    faces.Perform();
    if (const TopoDS_Shape fixed = faces.Shape(); !fixed.IsNull()) {
        shape = fixed;
    }
    ShapeFix_Wireframe edges(shape);
    edges.SetPrecision(small);
    edges.SetMaxTolerance(small);
    edges.ModeDropSmallEdges() = true;
    edges.FixSmallEdges();
    return edges.Shape().IsNull() ? shape : edges.Shape();
}

} // namespace

Result<std::vector<Fault>> FindFaults(const std::vector<Shape>& bodies, double small) {
    using Out = Result<std::vector<Fault>>;
    return Guarded("The faults could not be found", [&]() -> Out {
        std::vector<Fault> faults;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (!bodies[i].IsNull()) {
                AddFaults(faults, UnwrapShape(bodies[i]), static_cast<int>(i), small);
            }
        }
        return Out::Success(std::move(faults));
    });
}

Result<Healed> HealSurfaces(const std::vector<Shape>& bodies, const HealSpec& spec) {
    using Out = Result<Healed>;
    if (!(spec.gap > 0.0)) {
        return Out::Failure("The gap must be more than 0");
    }
    return Guarded("The surfaces could not be healed", [&]() -> Out {
        const auto before = FindFaults(bodies, spec.small);
        if (!before) {
            return Out::Failure(before.error);
        }
        Healed healed;
        healed.before = before.value;
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        for (const auto& body : bodies) {
            if (!body.IsNull()) {
                builder.Add(all, BRepBuilderAPI_Copy(UnwrapShape(body)).Shape()); // The repair changes what it gets
            }
        }
        if (SubShapes(all, TopAbs_FACE).IsEmpty()) {
            return Out::Failure("There are no faces to heal");
        }
        TopoDS_Shape shape = Repaired(all, spec.gap);
        if (spec.small > 0.0) {
            shape = WithoutSmall(shape, spec.small);
        }
        auto [sewn, gap] = Closed(shape, spec.gap);
        if (sewn.IsNull()) {
            return Out::Failure("No faces are left. Make the size of small edges smaller");
        }
        if (spec.hole > 0.0 && OpenEdges(sewn) > 0) {
            const auto [patched, count] = Patched(sewn, spec.hole, spec.gap);
            if (count > 0) {
                healed.patches = count;
                std::tie(sewn, gap) = Closed(patched, spec.gap);
            }
        }
        healed.closedGap = gap;
        auto [result, isSolid] = Solids(sewn);
        if (spec.mergeFaces) {
            ShapeUpgrade_UnifySameDomain unify(result, true, true, false);
            unify.Build();
            result = unify.Shape();
        }
        if (!BRepCheck_Analyzer(result).IsValid()) {
            result = Repaired(result, spec.gap);
            if (!BRepCheck_Analyzer(result).IsValid()) {
                return Out::Failure("Some faces are too damaged to repair. Try another gap");
            }
        }
        healed.shape = WrapShape(result);
        healed.isSolid = isSolid;
        AddFaults(healed.left, result, 0, spec.small);
        return Out::Success(std::move(healed));
    });
}

} // namespace spark3d::kernel
