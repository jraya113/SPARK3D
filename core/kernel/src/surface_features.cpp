#include "spark3d/kernel/surface_features.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "steady_order.hpp"
#include "surface_work.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFill.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomLProp_SLProps.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_HSequence.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::kernel::surface_work {

namespace {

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

std::optional<Side> SideOf(const TopoDS_Shape& edge, const TopoDS_Shape& face) {
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        if (it.Current().IsSame(edge)) {
            return Side{TopoDS::Edge(it.Current()), TopoDS::Face(face)};
        }
    }
    return std::nullopt;
}

Faces FacesOfEdges(const TopoDS_Shape& body) {
    Faces map;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, map);
    return map;
}

} // namespace

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return properties.Mass();
}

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

} // namespace spark3d::kernel::surface_work

namespace spark3d::kernel {

using namespace surface_work;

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

} // namespace spark3d::kernel
