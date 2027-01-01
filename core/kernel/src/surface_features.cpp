#include "spark3d/kernel/surface_features.hpp"

#include "occt_helpers.hpp"
#include "steady_order.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFill.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomAbs_JoinType.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_Surface.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_HSequence.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using Faces = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

constexpr double kSewing = 1.0e-4;
constexpr double kDegree = std::numbers::pi / 180.0;

TopoDS_Shape CopyOf(const TopoDS_Shape& shape) {
    return BRepBuilderAPI_Copy(shape, false).Shape();
}

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return properties.Mass();
}

/// The faces of `parts`, joined where they meet. One shell or face when they all hang together.
TopoDS_Shape Sewn(const std::vector<TopoDS_Shape>& parts) {
    BRepBuilderAPI_Sewing sewing(kSewing);
    int count = 0;
    TopoDS_Shape only;
    for (const auto& part : parts) {
        const ShapeMap faces = SubShapes(part, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            sewing.Add(faces(i));
            only = faces(i);
            ++count;
        }
    }
    if (count < 2) {
        return only;
    }
    sewing.Perform();
    return sewing.SewedShape();
}

Out CheckedSurface(const TopoDS_Shape& shape, const char* failure) {
    if (shape.IsNull() || SubShapes(shape, TopAbs_FACE).IsEmpty() || AreaOf(shape) < 1.0e-6 ||
        !BRepCheck_Analyzer(shape, true).IsValid()) {
        return Out::Failure(failure);
    }
    return Out::Success(WrapShape(shape));
}

/// The chosen faces as one shell, or as a face when there is one.
Out Together(const Shape& body, const std::vector<int>& indices) {
    const ShapeMap all = SubShapes(UnwrapShape(body), TopAbs_FACE);
    std::vector<TopoDS_Shape> chosen;
    for (const int index : indices) {
        if (index < 0 || index >= all.Extent()) {
            return Out::Failure("A face is missing");
        }
        chosen.push_back(CopyOf(all(index + 1)));
    }
    if (chosen.empty()) {
        return Out::Failure("Select at least one face");
    }
    const Shape joined = WrapShape(Sewn(chosen));
    return CountConnectedParts(joined) == 1 ? Out::Success(joined)
                                            : Out::Failure("The faces must meet along shared edges");
}

/// True for a face that goes all the way around, such as the side of a cylinder.
bool HasSeam(const TopoDS_Face& face) {
    for (TopExp_Explorer edge(face, TopAbs_EDGE); edge.More(); edge.Next()) {
        if (BRep_Tool::IsClosed(TopoDS::Edge(edge.Current()), face)) {
            return true;
        }
    }
    return false;
}

/// The only shell in a shape, so that offsets find one.
TopoDS_Shape ShellOf(const TopoDS_Shape& shape) {
    const ShapeMap shells = SubShapes(shape, TopAbs_SHELL);
    if (!shells.IsEmpty()) {
        return shells(1);
    }
    TopoDS_Shell shell;
    BRep_Builder builder;
    builder.MakeShell(shell);
    builder.Add(shell, shape);
    return shell;
}

/// An edge with the side of a face that it bounds.
struct Side {
    TopoDS_Edge edge; // Runs as it does in the face, whose material lies to its left
    TopoDS_Face face;
};

std::optional<Side> SideOf(const TopoDS_Shape& edge, const TopoDS_Shape& face) {
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        if (it.Current().IsSame(edge)) {
            return Side{TopoDS::Edge(it.Current()), TopoDS::Face(face)};
        }
    }
    return std::nullopt;
}

struct Frame {
    gp_Pnt at;
    gp_Dir normal;
    gp_Dir ahead; // Away from the face, at a right angle to the edge
};
std::optional<Frame> FrameAt(const Side& side, double parameter) {
    double first = 0.0;
    double last = 0.0;
    const Handle(Geom2d_Curve) trace = BRep_Tool::CurveOnSurface(side.edge, side.face, first, last);
    const BRepAdaptor_Curve curve(side.edge);
    gp_Pnt at;
    gp_Vec run;
    curve.D1(parameter, at, run);
    if (trace.IsNull() || run.Magnitude() < 1.0e-9) {
        return std::nullopt;
    }
    const gp_Pnt2d uv = trace->Value(parameter);
    GeomLProp_SLProps properties(BRep_Tool::Surface(side.face), uv.X(), uv.Y(), 1, 1.0e-9);
    if (!properties.IsNormalDefined()) {
        return std::nullopt;
    }
    gp_Dir normal = properties.Normal();
    if (side.face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    if (side.edge.Orientation() == TopAbs_REVERSED) {
        run.Reverse();
    }
    return Frame{at, normal, gp_Dir(run.Crossed(gp_Vec(normal)))};
}

using Direction = std::function<std::optional<gp_Dir>(double parameter)>;

/// The face that straight lines of this length sweep out along an edge.
TopoDS_Shape Strip(const TopoDS_Edge& edge, const Direction& direction, double length) {
    const BRepAdaptor_Curve curve(edge);
    const double first = curve.FirstParameter();
    const double last = curve.LastParameter();
    constexpr int kSamples = 48;
    std::vector<gp_Dir> ways;
    for (int i = 0; i <= kSamples; ++i) {
        const auto way = direction(first + (last - first) * i / kSamples);
        if (!way) {
            return {};
        }
        ways.push_back(*way);
    }
    const auto all = [&](const std::function<gp_Dir(double)>& expected) {
        for (int i = 0; i <= kSamples; ++i) {
            const double at = first + (last - first) * i / kSamples;
            if (ways[static_cast<std::size_t>(i)].Angle(expected(at)) > 1.0e-6) {
                return false;
            }
        }
        return true;
    };
    const auto forward = TopoDS::Edge(CopyOf(edge).Oriented(TopAbs_FORWARD));
    const gp_Vec start = gp_Vec(ways.front()) * length;
    if (all([&](double) { return ways.front(); })) {
        return BRepPrimAPI_MakePrism(forward, start).Shape();
    }
    if (curve.GetType() == GeomAbs_Circle) {
        const gp_Ax1 axis = curve.Circle().Axis();
        if (all([&](double at) { return ways.front().Rotated(axis, at - first); })) {
            const gp_Pnt from = curve.Value(first);
            const TopoDS_Edge line = BRepBuilderAPI_MakeEdge(from, from.Translated(start)).Edge();
            return last - first > 2.0 * std::numbers::pi - 1.0e-6
                       ? BRepPrimAPI_MakeRevol(line, axis).Shape()
                       : BRepPrimAPI_MakeRevol(line, axis, last - first).Shape();
        }
    }
    const bool closed = curve.Value(first).Distance(curve.Value(last)) < Precision::Confusion();
    const int count = closed ? kSamples : kSamples + 1;
    Handle(NCollection_HArray1<gp_Pnt>) points = new NCollection_HArray1<gp_Pnt>(1, count);
    for (int i = 0; i < count; ++i) {
        const gp_Pnt at = curve.Value(first + (last - first) * i / kSamples);
        points->SetValue(i + 1, at.Translated(gp_Vec(ways[static_cast<std::size_t>(i)]) * length));
    }
    GeomAPI_Interpolate through(points, closed, Precision::Confusion());
    through.Perform();
    if (!through.IsDone()) {
        return {};
    }
    return BRepFill::Face(forward, BRepBuilderAPI_MakeEdge(through.Curve()).Edge());
}

Faces FacesOfEdges(const TopoDS_Shape& body) {
    Faces map;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, map);
    return map;
}

/// The chosen edges of a body, each with its faces. Edges that only close a round face are left out.
Result<std::vector<std::vector<Side>>> SidesOf(const TopoDS_Shape& body, const std::vector<int>& indices) {
    using SidesOut = Result<std::vector<std::vector<Side>>>;
    const ShapeMap all = SubShapes(body, TopAbs_EDGE);
    const Faces faces = FacesOfEdges(body);
    std::vector<std::vector<Side>> sides;
    for (const int index : indices) {
        if (index < 0 || index >= all.Extent()) {
            return SidesOut::Failure("An edge is missing");
        }
        std::vector<Side> own;
        if (faces.Contains(all(index + 1))) {
            for (const TopoDS_Shape& face : faces.FindFromKey(all(index + 1))) {
                const bool known = std::any_of(own.begin(), own.end(), [&](const Side& s) { return s.face.IsSame(face); });
                if (auto side = known ? std::nullopt : SideOf(all(index + 1), face)) {
                    own.push_back(std::move(*side));
                }
            }
        }
        if (own.empty() || BRep_Tool::Degenerated(own.front().edge)) {
            return SidesOut::Failure("This edge has no face beside it");
        }
        sides.push_back(std::move(own));
    }
    return sides.empty() ? SidesOut::Failure("Select at least one edge") : SidesOut::Success(std::move(sides));
}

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

Result<Shape> MakeLines(const std::vector<ProfileCurve>& curves, const Plane3& plane) {
    return Guarded("The sketch could not be read", [&]() -> Out {
        Handle(NCollection_HSequence<TopoDS_Shape>) edges = new NCollection_HSequence<TopoDS_Shape>();
        for (const auto& curve : curves) {
            if (const TopoDS_Edge edge = MakeCurveEdge(curve, plane); !edge.IsNull()) {
                edges->Append(edge);
            }
        }
        if (edges->IsEmpty()) {
            return Out::Failure("The sketch has no lines");
        }
        const auto wires = ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, kSewing, false);
        TopoDS_Compound lines;
        BRep_Builder builder;
        builder.MakeCompound(lines);
        for (int i = 1; i <= wires->Length(); ++i) {
            builder.Add(lines, wires->Value(i));
        }
        return Out::Success(WrapShape(lines));
    });
}

Result<Shape> ExtrudeLines(const Shape& lines, const Vec3& path) {
    return Guarded("The sketch could not be extruded", [&]() -> Out {
        if (ToVector(path).Magnitude() < Precision::Confusion()) {
            return Out::Failure("The extrusion distance must be positive");
        }
        const TopoDS_Shape swept = BRepPrimAPI_MakePrism(CopyOf(UnwrapShape(lines)), ToVector(path)).Shape();
        return CheckedSurface(Sewn({swept}), "The sketch could not be extruded");
    });
}

Result<Shape> RevolveLines(const Shape& lines, const Axis3& axis, double angleDegrees) {
    return Guarded("The sketch could not be turned", [&]() -> Out {
        if (angleDegrees <= 0.0 || angleDegrees > 360.0 + 1.0e-9) {
            return Out::Failure("The angle must be between 0 and 360 degrees");
        }
        const gp_Ax1 around(ToPoint(axis.origin), ToDirection(axis.direction));
        const TopoDS_Shape profile = CopyOf(UnwrapShape(lines));
        const TopoDS_Shape swept = angleDegrees > 360.0 - 1.0e-9
                                       ? BRepPrimAPI_MakeRevol(profile, around).Shape()
                                       : BRepPrimAPI_MakeRevol(profile, around, angleDegrees * kDegree).Shape();
        return CheckedSurface(Sewn({swept}), "The sketch could not be turned. It may cross the axis");
    });
}

Result<Shape> SweepLines(const Shape& lines, const Shape& path, SweepOrientation orientation) {
    return Guarded("The sketch could not be swept", [&]() -> Out {
        const ShapeMap wires = SubShapes(UnwrapShape(lines), TopAbs_WIRE);
        if (wires.IsEmpty() || path.IsNull()) {
            return Out::Failure("A sweep needs a sketch and a path");
        }
        const char* failure = "The sketch cannot follow this path. A bend may be too tight for its size";
        std::vector<TopoDS_Shape> parts;
        for (int i = 1; i <= wires.Extent(); ++i) {
            BRepOffsetAPI_MakePipeShell pipe(TopoDS::Wire(UnwrapShape(path)));
            if (orientation == SweepOrientation::Parallel) {
                pipe.SetMode(gp_Ax2());
            } else {
                pipe.SetMode(false);
                pipe.SetTransitionMode(BRepBuilderAPI_RightCorner);
            }
            pipe.Add(CopyOf(wires(i)), false, false);
            if (!pipe.IsReady()) {
                return Out::Failure(failure);
            }
            pipe.Build();
            if (!pipe.IsDone()) {
                return Out::Failure(failure);
            }
            parts.push_back(pipe.Shape());
        }
        return CheckedSurface(Sewn(parts), failure);
    });
}

Result<Shape> LoftLines(const std::vector<Shape>& sections, bool ruled, const Shape& centerline, bool matched) {
    return Guarded("The sections could not be joined", [&]() -> Out {
        if (sections.size() < 2) {
            return Out::Failure("A loft needs at least two sections");
        }
        std::vector<TopoDS_Shape> parts;
        int open = 0;
        int closed = 0;
        for (std::size_t i = 0; i < sections.size(); ++i) {
            const TopoDS_Shape& section = UnwrapShape(sections[i]);
            if (section.IsNull()) {
                return Out::Failure("A section is empty");
            }
            if (section.ShapeType() == TopAbs_VERTEX) {
                if (i != 0 && i + 1 != sections.size()) {
                    return Out::Failure("Only the first or the last section of a loft can be a point");
                }
                parts.push_back(section);
                continue;
            }
            const ShapeMap wires = SubShapes(section, TopAbs_WIRE);
            if (wires.Extent() != 1) {
                return Out::Failure("Each section of a loft must be one line without branches");
            }
            parts.push_back(CopyOf(wires(1)));
            const BRepAdaptor_CompCurve curve(TopoDS::Wire(parts.back()));
            const bool isClosed =
                curve.Value(curve.FirstParameter()).Distance(curve.Value(curve.LastParameter())) < kSewing;
            ++(isClosed ? closed : open);
        }
        if (open + closed == 0 || (open > 0 && closed > 0)) {
            return Out::Failure(open > 0 ? "The sections must be all open or all closed"
                                         : "A loft needs at least one section that is not a point");
        }
        const char* failure = "The sections could not be joined. They may cross each other";
        if (!centerline.IsNull()) {
            BRepOffsetAPI_MakePipeShell pipe(TopoDS::Wire(UnwrapShape(centerline)));
            pipe.SetMode(false);
            for (const auto& part : parts) {
                pipe.Add(part, false, false);
            }
            if (!pipe.IsReady()) {
                return Out::Failure("The centerline does not pass the sections");
            }
            pipe.Build();
            return pipe.IsDone() ? CheckedSurface(pipe.Shape(), failure) : Out::Failure(failure);
        }
        BRepOffsetAPI_ThruSections loft(false, ruled);
        loft.CheckCompatibility(!matched);
        for (const auto& part : parts) {
            if (part.ShapeType() == TopAbs_VERTEX) {
                loft.AddVertex(TopoDS::Vertex(part));
            } else {
                loft.AddWire(TopoDS::Wire(part));
            }
        }
        loft.Build();
        return loft.IsDone() ? CheckedSurface(loft.Shape(), failure) : Out::Failure(failure);
    });
}

Result<Shape> OffsetFaces(const Shape& body, const std::vector<int>& faces, double distance) {
    return Guarded("The faces could not be offset", [&]() -> Out {
        const auto joined = Together(body, faces);
        if (!joined || std::abs(distance) < Precision::Confusion()) {
            return joined;
        }
        const char* failure = "The faces cannot be moved this far. A curve in them may be too tight";
        const TopoDS_Shape shell = ShellOf(UnwrapShape(joined.value));
        BRepOffsetAPI_MakeOffsetShape offset;
        GuardLibrary([&] {
            offset.PerformByJoin(shell, distance, 1.0e-4, BRepOffset_Skin, false, false,
                                 GeomAbs_Intersection);
        });
        if (!offset.IsDone()) {
            return Out::Failure(failure);
        }
        return CheckedSurface(Sewn({detail::OffsetInSteadyOrder(shell, offset)}), failure);
    });
}

Result<Shape> ThickenFaces(const Shape& body, const std::vector<int>& faces, double thickness, bool middle) {
    return Guarded("The faces could not be thickened", [&]() -> Out {
        if (std::abs(thickness) < Precision::Confusion()) {
            return Out::Failure("The thickness must not be 0");
        }
        const auto base = OffsetFaces(body, faces, middle ? -0.5 * thickness : 0.0);
        if (!base) {
            return base;
        }
        // The simple way leaves a tube behind that later unions lose, so not for faces that close at a seam.
        const ShapeMap single = SubShapes(UnwrapShape(base.value), TopAbs_FACE);
        if (single.Extent() == 1 && !HasSeam(TopoDS::Face(single(1)))) {
            if (auto simple = KernelAdapter::ThickenSurface(base.value, thickness)) {
                return simple;
            }
        }
        const char* failure = "The faces cannot be made this thick. A curve in them may be too tight";
        const TopoDS_Shape shell = ShellOf(UnwrapShape(base.value));
        BRepOffset_MakeOffset maker;
        maker.Initialize(shell, thickness, 1.0e-4, BRepOffset_Skin, false, false,
                         GeomAbs_Intersection, true);
        GuardLibrary([&maker] { maker.MakeOffsetShape(); });
        if (!maker.IsDone()) {
            return Out::Failure(failure);
        }
        const ShapeMap solids = SubShapes(detail::OffsetInSteadyOrder(shell, maker), TopAbs_SOLID);
        if (solids.Extent() != 1) {
            return Out::Failure(failure);
        }
        TopoDS_Solid solid = TopoDS::Solid(solids(1));
        BRepLib::OrientClosedSolid(solid);
        return CheckedSurface(solid, failure);
    });
}

Result<Shape> RuledFromEdges(const Shape& body, const std::vector<int>& edges, const RuledSpec& spec) {
    return Guarded("The surface could not be made", [&]() -> Out {
        if (spec.length < Precision::Confusion()) {
            return Out::Failure("The length must be positive");
        }
        const auto sides = SidesOf(UnwrapShape(body), edges);
        if (!sides) {
            return Out::Failure(sides.error);
        }
        std::vector<TopoDS_Shape> strips;
        for (const auto& own : sides.value) {
            const Side& side = spec.otherFace && own.size() > 1 ? own[1] : own[0];
            const double angle = spec.angleDegrees * kDegree;
            const auto direction = [&](double at) -> std::optional<gp_Dir> {
                if (spec.alongDirection) {
                    return ToDirection(spec.direction);
                }
                const auto frame = FrameAt(side, at);
                return frame ? std::optional(gp_Dir(gp_Vec(frame->normal) * std::cos(angle) +
                                                    gp_Vec(frame->ahead) * std::sin(angle)))
                             : std::nullopt;
            };
            strips.push_back(Strip(side.edge, direction, spec.length));
            if (strips.back().IsNull() || AreaOf(strips.back()) < 1.0e-6) {
                return Out::Failure("An edge runs along the direction of the surface. Choose another direction");
            }
        }
        return CheckedSurface(Sewn(strips), "The surface would cross itself. Use a smaller length");
    });
}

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
