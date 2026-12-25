#include "spark3d/kernel/solid_features.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAbs_JoinType.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_HSequence.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <string>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;

Vec3 Scaled(const gp_Dir& direction, double length) {
    return {direction.X() * length, direction.Y() * length, direction.Z() * length};
}

/// Lowest and highest position along `direction`, measured from `origin`.
std::pair<double, double> SpanAlong(const TopoDS_Shape& shape, const gp_Pnt& origin, const gp_Dir& direction) {
    // Turning the shape so that `direction` is Z gives a tight box in that direction.
    gp_Trsf turn;
    turn.SetTransformation(gp_Ax3(origin, direction));
    Bnd_Box box;
    BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(shape, turn, true).Shape(), box, false, false);
    if (box.IsVoid()) {
        return {0.0, 0.0};
    }
    return {box.CornerMin().Z(), box.CornerMax().Z()};
}

double DiagonalOf(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    return box.IsVoid() ? 0.0 : std::sqrt(box.SquareExtent());
}

/// True when the shape has a flat face in this plane.
bool HasFaceIn(const TopoDS_Shape& shape, const gp_Pnt& at, const gp_Dir& normal) {
    const ShapeMap faces = SubShapes(shape, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        if (surface.GetType() == GeomAbs_Plane && surface.Plane().Axis().Direction().IsParallel(normal, 1.0e-6) &&
            std::abs(gp_Vec(at, surface.Plane().Location()).Dot(gp_Vec(normal))) < kNear) {
            return true;
        }
    }
    return false;
}

/// The part of a long extrusion that starts at the profile, after something divided it.
Out KeepStart(const TopoDS_Shape& pieces, const gp_Pnt& start, const gp_Dir& direction, double length,
              const char* noEnd) {
    std::vector<Shape> kept;
    const gp_Pnt end = start.Translated(gp_Vec(direction) * length);
    const ShapeMap solids = SubShapes(pieces, TopAbs_SOLID);
    for (int i = 1; i <= solids.Extent(); ++i) {
        if (!HasFaceIn(solids.FindKey(i), start, direction)) {
            continue;
        }
        if (HasFaceIn(solids.FindKey(i), end, direction)) {
            return Out::Failure(noEnd);
        }
        kept.push_back(WrapShape(solids.FindKey(i)));
    }
    return kept.empty() ? Out::Failure(noEnd) : UniteSolids(kept);
}

/// Sweeps closed wires, which must follow each other along the path, into one solid.
Out SweepWires(const std::vector<TopoDS_Shape>& sections, const TopoDS_Wire& path,
               const std::optional<gp_Ax2>& fixedFrame) {
    BRepOffsetAPI_MakePipeShell pipe(path);
    if (fixedFrame) {
        pipe.SetMode(*fixedFrame);
    } else {
        pipe.SetMode(false); // Keeps the profile from spinning around a path in space.
        pipe.SetTransitionMode(BRepBuilderAPI_RightCorner);
    }
    for (const auto& section : sections) {
        pipe.Add(section, false, false);
    }
    if (!pipe.IsReady()) {
        return Out::Failure(PipeError(pipe.GetStatus()));
    }
    pipe.Build();
    if (!pipe.IsDone() || !pipe.MakeSolid()) {
        return Out::Failure(PipeError(pipe.GetStatus()));
    }
    TopoDS_Shape swept = pipe.Shape();
    OrientSolid(swept);
    return Checked(swept, PipeError(BRepBuilderAPI_PipeNotDone));
}

/// An open sketch line that was made long enough to leave the body at both ends.
struct LongLine {
    TopoDS_Wire line;
    TopoDS_Wire longer;
    gp_Pnt before; // Where the longer line starts
    gp_Pnt after;
    double reach = 0.0; // Farther than anything in the body
};
Result<LongLine> Lengthen(const std::vector<ProfileCurve>& curves, const Plane3& plane, const Shape& body) {
    using LongOut = Result<LongLine>;
    const auto path = MakePath(curves, plane);
    if (!path) {
        return LongOut::Failure("Draw one open line, without branches");
    }
    LongLine out;
    out.line = TopoDS::Wire(UnwrapShape(path.value));
    const WireEnds ends = EndsOf(out.line);
    if (ends.start.Distance(ends.end) < kNear) {
        return LongOut::Failure("Draw one open line, without branches");
    }
    const Bnd_Box box = [&] {
        Bnd_Box both;
        BRepBndLib::Add(UnwrapShape(body), both);
        BRepBndLib::Add(out.line, both);
        return both;
    }();
    out.reach = 2.0 * std::sqrt(box.SquareExtent()) + 1.0;
    out.before = ends.start.Translated(ends.startDirection.Normalized() * -out.reach);
    out.after = ends.end.Translated(ends.endDirection.Normalized() * out.reach);
    BRepBuilderAPI_MakeWire longer;
    longer.Add(BRepBuilderAPI_MakeEdge(out.before, ends.start).Edge());
    longer.Add(out.line);
    longer.Add(BRepBuilderAPI_MakeEdge(ends.end, out.after).Edge());
    if (!longer.IsDone()) {
        return LongOut::Failure("The ends of the line could not be lengthened");
    }
    out.longer = longer.Wire();
    return LongOut::Success(out);
}

} // namespace

Result<Shape> ExtrudeTapered(const Shape& faces, const Vec3& path, double taperDegrees) {
    if (std::abs(taperDegrees) < 1.0e-9) {
        return ExtrudeFaces(faces, path);
    }
    return Guarded("The profile could not be extruded", [&]() -> Out {
        if (std::abs(taperDegrees) >= 89.0) {
            return Out::Failure("The taper must be less than 89 degrees");
        }
        const auto plane = PlaneOf(UnwrapShape(faces));
        const gp_Vec along = ToVector(path);
        if (!plane || along.Magnitude() < Precision::Confusion()) {
            return Out::Failure("The extrusion distance must be positive");
        }
        const char* tooMuch = "The taper is too large for this distance, because side faces would meet";
        std::vector<Shape> solids;
        const ShapeMap all = SubShapes(UnwrapShape(faces), TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i) {
            const TopoDS_Shape profile = CopyOf(all.FindKey(i));
            BRepPrimAPI_MakePrism prism(profile, along);
            BRepOffsetAPI_DraftAngle draft(prism.Shape());
            const ShapeMap edges = SubShapes(profile, TopAbs_EDGE);
            for (int e = 1; e <= edges.Extent(); ++e) {
                for (const TopoDS_Shape& side : prism.Generated(edges.FindKey(e))) {
                    if (side.ShapeType() != TopAbs_FACE) {
                        continue;
                    }
                    draft.Add(TopoDS::Face(side), gp_Dir(along), taperDegrees * std::numbers::pi / 180.0, *plane);
                    if (!draft.AddDone()) {
                        return Out::Failure("A side of this profile cannot have a taper. Lines, arcs and "
                                            "circles can");
                    }
                }
            }
            draft.Build();
            if (!draft.IsDone()) {
                return Out::Failure(tooMuch);
            }
            const auto solid = Checked(draft.Shape(), tooMuch);
            if (!solid) {
                return solid;
            }
            const auto volume = KernelAdapter::ComputeVolume(solid.value);
            const auto straight = KernelAdapter::ComputeVolume(WrapShape(prism.Shape()));
            const auto [low, high] = SpanAlong(draft.Shape(), plane->Location(), gp_Dir(along));
            if (!volume || !straight || volume.value <= 0.0 ||
                (volume.value < straight.value) != (taperDegrees > 0.0) || low < -kNear ||
                high > along.Magnitude() + kNear) {
                return Out::Failure(tooMuch);
            }
            solids.push_back(solid.value);
        }
        return UniteSolids(solids);
    });
}

double ReachAlong(const Shape& body, const Vec3& origin, const Vec3& direction) {
    try {
        return SpanAlong(UnwrapShape(body), ToPoint(origin), ToDirection(direction)).second;
    } catch (const Standard_Failure&) {
        return 0.0;
    }
}

std::vector<std::pair<double, double>> StretchesAlong(const Shape& shape, const Vec3& origin, const Vec3& direction) {
    constexpr double touching = 1.0e-3;
    try {
        std::vector<std::pair<double, double>> all;
        for (TopExp_Explorer solids(UnwrapShape(shape), TopAbs_SOLID); solids.More(); solids.Next()) {
            all.push_back(SpanAlong(solids.Current(), ToPoint(origin), ToDirection(direction)));
        }
        std::sort(all.begin(), all.end());
        std::vector<std::pair<double, double>> out;
        for (const auto& next : all) {
            if (!out.empty() && next.first < out.back().second + touching) {
                out.back().second = std::max(out.back().second, next.second);
            } else {
                out.push_back(next);
            }
        }
        return out;
    } catch (const Standard_Failure&) {
        return {};
    }
}

bool IsWalledIn(const Shape& body, const Vec3& at, const Vec3& axis) {
    constexpr int directions = 16;
    constexpr int openSide = 6; // So many free directions side by side, 135 degrees, leave room for a hand
    try {
        const gp_Pnt from = ToPoint(at);
        const gp_Ax2 frame(from, ToDirection(axis));
        IntCurvesFace_ShapeIntersector rays;
        rays.Load(UnwrapShape(body), Precision::Confusion());
        int free = 0;
        // Around twice, for an open side that lies across the first direction.
        for (int i = 0; i < 2 * directions; ++i) {
            const double turn = (i + 0.5) * 2.0 * std::numbers::pi / directions;
            const gp_Dir way(gp_Vec(frame.XDirection()) * std::cos(turn) + gp_Vec(frame.YDirection()) * std::sin(turn));
            rays.PerformNearest(gp_Lin(from, way), 0.0, Precision::Infinite());
            free = rays.IsDone() && rays.NbPnt() > 0 ? 0 : free + 1;
            if (free >= openSide) {
                return false;
            }
        }
        return true;
    } catch (const Standard_Failure&) {
        return true;
    }
}

Result<Shape> ExtrudeToFace(const Shape& faces, const Vec3& direction, const Shape& body, int faceIndex,
                            double taperDegrees) {
    return Guarded("The profile could not be extruded to this face", [&]() -> Out {
        const auto plane = PlaneOf(UnwrapShape(faces));
        const auto target = KernelAdapter::GetFaceSubShape(body, faceIndex);
        if (!plane || !target) {
            return Out::Failure("Select the face where the extrusion ends");
        }
        const char* missed = "The profile does not meet this face completely in this direction";
        const gp_Dir along = ToDirection(direction);
        const gp_Pnt start = plane->Location();
        const TopoDS_Shape profile = CopyOf(UnwrapShape(faces));
        TopoDS_Shape limit = CopyOf(UnwrapShape(target.value));
        double length = 0.0;
        if (const auto flat = PlaneOf(limit)) {
            const gp_Dir normal = flat->Axis().Direction();
            const double slope = along.Dot(normal);
            if (std::abs(slope) < 1.0e-6) {
                return Out::Failure("This face runs in the direction of the extrusion. Select another one");
            }
            const auto [low, high] = SpanAlong(profile, flat->Location(), normal);
            const double first = -low / slope;
            const double last = -high / slope;
            if (std::min(first, last) < kNear) {
                return Out::Failure(missed);
            }
            length = std::max(first, last) * 1.1 + 1.0;
            const double size = 4.0 * (length + DiagonalOf(profile) +
                                       flat->Location().Distance(start));
            limit = BRepBuilderAPI_MakeFace(*flat, -size, size, -size, size).Face();
        } else {
            length = SpanAlong(limit, start, along).second * 1.1 + 1.0;
            if (length <= 1.0) {
                return Out::Failure(missed);
            }
        }
        const auto prism = ExtrudeTapered(faces, Scaled(along, length), taperDegrees);
        if (!prism) {
            return prism;
        }
        NCollection_List<TopoDS_Shape> objects;
        NCollection_List<TopoDS_Shape> tools;
        objects.Append(CopyOf(UnwrapShape(prism.value)));
        tools.Append(limit);
        BRepAlgoAPI_Splitter split;
        split.SetArguments(objects);
        split.SetTools(tools);
        split.Build();
        return split.IsDone() ? KeepStart(split.Shape(), start, along, length, missed) : Out::Failure(missed);
    });
}

Result<Shape> ExtrudeToNext(const Shape& faces, const Vec3& direction, const Shape& body, bool inside,
                            double taperDegrees) {
    return Guarded("The profile could not be extruded to the next face", [&]() -> Out {
        const auto plane = PlaneOf(UnwrapShape(faces));
        if (!plane) {
            return Out::Failure("The profile is not flat");
        }
        const gp_Dir along = ToDirection(direction);
        const gp_Pnt start = plane->Location();
        const char* noEnd = inside ? "The profile must lie on the body and point into it"
                                   : "The body does not close off the whole profile in this direction";
        const double length = SpanAlong(UnwrapShape(body), start, along).second * 1.1 + 1.0;
        if (length <= 1.0) {
            return Out::Failure(noEnd);
        }
        const auto prism = ExtrudeTapered(faces, Scaled(along, length), taperDegrees);
        if (!prism) {
            return prism;
        }
        const auto divided = KernelAdapter::Boolean(prism.value, body,
                                                    inside ? BooleanOp::Common : BooleanOp::Cut);
        return divided ? KeepStart(UnwrapShape(divided.value), start, along, length, noEnd)
                       : Out::Failure(noEnd);
    });
}

Result<Shape> MakePath(const std::vector<ProfileCurve>& curves, const Plane3& plane) {
    return Guarded("The path could not be built", [&]() -> Out {
        Handle(NCollection_HSequence<TopoDS_Shape>) edges = new NCollection_HSequence<TopoDS_Shape>();
        for (const auto& curve : curves) {
            if (const TopoDS_Edge edge = MakeCurveEdge(curve, plane); !edge.IsNull()) {
                edges->Append(edge);
            }
        }
        return ChainOf(edges);
    });
}

Result<Shape> MakePathFromEdges(const Shape& body, const std::vector<int>& edgeIndices) {
    return Guarded("The path could not be built", [&]() -> Out {
        Handle(NCollection_HSequence<TopoDS_Shape>) edges = new NCollection_HSequence<TopoDS_Shape>();
        for (const int index : edgeIndices) {
            const auto edge = KernelAdapter::GetEdgeSubShape(body, index);
            if (!edge) {
                return edge;
            }
            edges->Append(CopyOf(UnwrapShape(edge.value)).Oriented(TopAbs_FORWARD));
        }
        return ChainOf(edges);
    });
}

Result<Shape> SweepFaces(const Shape& faces, const Shape& path, SweepOrientation orientation) {
    return Guarded("The profile could not be swept", [&]() -> Out {
        const auto plane = PlaneOf(UnwrapShape(faces));
        if (!plane || path.IsNull()) {
            return Out::Failure("A sweep needs a flat profile and a path");
        }
        const TopoDS_Wire spine = TopoDS::Wire(UnwrapShape(path));
        const WireEnds ends = EndsOf(spine);
        const gp_Vec normal(plane->Axis().Direction());
        const bool startsHere = std::abs(gp_Vec(plane->Location(), ends.start).Dot(normal)) <=
                                std::abs(gp_Vec(plane->Location(), ends.end).Dot(normal));
        const gp_Vec tangent = startsHere ? ends.startDirection : ends.endDirection;
        if (std::abs(tangent.Dot(normal)) < 0.02 * tangent.Magnitude()) {
            return Out::Failure("The path runs along the plane of the profile. Draw it on another plane");
        }
        std::optional<gp_Ax2> frame;
        if (orientation == SweepOrientation::Parallel) {
            frame = gp_Ax2(plane->Location(), plane->Axis().Direction(), plane->XAxis().Direction());
        }
        std::vector<Shape> solids;
        const ShapeMap all = SubShapes(UnwrapShape(faces), TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i) {
            const TopoDS_Face face = TopoDS::Face(all.FindKey(i));
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            auto solid = SweepWires({outer}, spine, frame);
            const ShapeMap wires = SubShapes(face, TopAbs_WIRE);
            for (int w = 1; solid && w <= wires.Extent(); ++w) {
                if (wires.FindKey(w).IsSame(outer)) {
                    continue;
                }
                const auto hole = SweepWires({wires.FindKey(w)}, spine, frame);
                solid = hole ? KernelAdapter::Boolean(solid.value, hole.value, BooleanOp::Cut) : hole;
            }
            if (!solid) {
                return solid;
            }
            solids.push_back(solid.value);
        }
        return UniteSolids(solids);
    });
}

Result<Shape> MakePointSection(const Vec3& at) {
    return Out::Success(WrapShape(BRepBuilderAPI_MakeVertex(ToPoint(at)).Vertex()));
}

Result<Shape> LoftSections(const std::vector<Shape>& sections, bool ruled, const Shape& centerline, bool matched) {
    return Guarded("The sections could not be joined", [&]() -> Out {
        if (sections.size() < 2) {
            return Out::Failure("A loft needs at least two sections");
        }
        std::vector<TopoDS_Shape> wires;
        for (std::size_t i = 0; i < sections.size(); ++i) {
            const TopoDS_Shape& section = UnwrapShape(sections[i]);
            if (!section.IsNull() && section.ShapeType() == TopAbs_VERTEX) {
                if (i != 0 && i + 1 != sections.size()) {
                    return Out::Failure("Only the first or the last section of a loft can be a point");
                }
                wires.push_back(section);
                continue;
            }
            const ShapeMap loops = SubShapes(section, TopAbs_WIRE);
            if (loops.Extent() != 1) {
                return Out::Failure("Each section of a loft must be one closed loop without holes");
            }
            wires.push_back(CopyOf(loops.FindKey(1)));
        }
        if (wires.size() == 2 && wires[0].ShapeType() == TopAbs_VERTEX && wires[1].ShapeType() == TopAbs_VERTEX) {
            return Out::Failure("A loft needs at least one section that is not a point");
        }
        if (!centerline.IsNull()) {
            return SweepWires(wires, TopoDS::Wire(UnwrapShape(centerline)), std::nullopt);
        }
        BRepOffsetAPI_ThruSections loft(true, ruled);
        loft.CheckCompatibility(!matched);
        for (const auto& wire : wires) {
            if (wire.ShapeType() == TopAbs_VERTEX) {
                loft.AddVertex(TopoDS::Vertex(wire));
            } else {
                loft.AddWire(TopoDS::Wire(wire));
            }
        }
        loft.Build();
        const char* failed = "The sections could not be joined. They may cross each other";
        if (!loft.IsDone()) {
            return Out::Failure(failed);
        }
        TopoDS_Shape solid = loft.Shape();
        OrientSolid(solid);
        return Checked(solid, failed);
    });
}

Result<Shape> MakeRibFromCurves(const Shape& body, const SketchRib& rib) {
    return Guarded("The rib could not be built", [&]() -> Out {
        if (rib.thickness <= Precision::Confusion()) {
            return Out::Failure("The rib needs a thickness");
        }
        if (rib.draftDegrees < 0.0 || rib.draftDegrees > 45.0 || (rib.withinPlane && rib.draftDegrees > 0.0)) {
            return Out::Failure("A draft angle works from 0 to 45 degrees, on a rib that grows out of its sketch");
        }
        const auto longLine = Lengthen(rib.curves, rib.plane, body);
        if (!longLine) {
            return Out::Failure(longLine.error);
        }
        const auto& [line, longer, before, after, reach] = longLine.value;
        const WireEnds ends = EndsOf(line);
        const gp_Vec normal(ToDirection(rib.plane.normal));
        gp_Vec grow = rib.withinPlane ? normal.Crossed(gp_Vec(ends.start, ends.end)).Normalized() : normal;
        if (rib.flipped) {
            grow.Reverse();
        }

        TopoDS_Shape slab;
        if (rib.withinPlane) {
            const TopoDS_Shape area = BRepPrimAPI_MakePrism(longer, grow * reach).Shape();
            gp_Trsf half;
            half.SetTranslation(normal * (-0.5 * rib.thickness));
            slab = BRepPrimAPI_MakePrism(BRepBuilderAPI_Transform(area, half, true).Shape(),
                                         normal * rib.thickness).Shape();
        } else {
            const auto band = BandAlong(longer, gp_Pln(ToPoint(rib.plane.origin), ToDirection(rib.plane.normal)),
                                        0.5 * rib.thickness, 0.5 * rib.thickness, "The rib is too thick for its bends");
            if (!band) {
                return band;
            }
            if (rib.draftDegrees > 0.0) {
                const gp_Vec way = grow * reach;
                const auto leaning = ExtrudeTapered(band.value, {way.X(), way.Y(), way.Z()}, -rib.draftDegrees);
                if (!leaning) {
                    return leaning;
                }
                slab = UnwrapShape(leaning.value);
            } else {
                slab = BRepPrimAPI_MakePrism(UnwrapShape(band.value), grow * reach).Shape();
            }
        }
        const auto united = UniteSolids({WrapShape(slab)});
        const auto divided = united ? KernelAdapter::Boolean(united.value, body, BooleanOp::Cut) : united;
        if (!divided) {
            return divided;
        }

        gp_Trsf away;
        away.SetTranslation(grow * reach);
        const TopoDS_Shape far = BRepBuilderAPI_Transform(longer, away, true).Shape();
        const std::array<TopoDS_Shape, 3> limits{
            far, BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeVertex(before).Vertex(), grow * reach).Shape(),
            BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeVertex(after).Vertex(), grow * reach).Shape()};
        const BRepAdaptor_CompCurve drawn(line);
        std::vector<Shape> kept;
        const ShapeMap solids = SubShapes(UnwrapShape(divided.value), TopAbs_SOLID);
        for (int i = 1; i <= solids.Extent(); ++i) {
            const TopoDS_Shape& piece = solids.FindKey(i);
            const auto touches = [&](const TopoDS_Shape& other) {
                const BRepExtrema_DistShapeShape distance(piece, other);
                return distance.IsDone() && distance.Value() < kNear;
            };
            bool onLine = false;
            for (int k = 1; k < 20 && !onLine; ++k) {
                const double at = drawn.FirstParameter() +
                                  (drawn.LastParameter() - drawn.FirstParameter()) * k / 20.0;
                onLine = touches(BRepBuilderAPI_MakeVertex(drawn.Value(at)).Vertex());
            }
            if (!onLine) {
                continue;
            }
            if (std::any_of(limits.begin(), limits.end(), touches)) {
                return Out::Failure("The body does not close off the rib on this side");
            }
            kept.push_back(WrapShape(piece));
        }
        return kept.empty() ? Out::Failure("The rib lies inside the body") : UniteSolids(kept);
    });
}

Result<Shape> SideOfPlane(const Plane3& plane, const Shape& body) {
    return Guarded("The plane could not be used for a cut", [&]() -> Out {
        const gp_Pln surface(ToPoint(plane.origin), ToDirection(plane.normal));
        Bnd_Box box;
        BRepBndLib::Add(UnwrapShape(body), box);
        box.Add(surface.Location());
        const double size = 2.0 * std::sqrt(box.SquareExtent()) + 1.0;
        const TopoDS_Face face = BRepBuilderAPI_MakeFace(surface, -size, size, -size, size).Face();
        return Out::Success(
            WrapShape(BRepPrimAPI_MakePrism(face, gp_Vec(surface.Axis().Direction()) * size).Shape()));
    });
}

Result<Shape> SideOfCurves(const std::vector<ProfileCurve>& curves, const Plane3& plane, const Shape& body) {
    return Guarded("The line could not be used for a cut", [&]() -> Out {
        const auto line = Lengthen(curves, plane, body);
        if (!line) {
            return Out::Failure(line.error);
        }
        const gp_Vec normal(ToDirection(plane.normal));
        const WireEnds ends = EndsOf(line.value.line);
        const gp_Vec side = normal.Crossed(gp_Vec(ends.start, ends.end)).Normalized();
        const double reach = line.value.reach;
        gp_Trsf below;
        below.SetTranslation(normal * -reach);
        const TopoDS_Shape area = BRepBuilderAPI_Transform(
            BRepPrimAPI_MakePrism(line.value.longer, side * reach).Shape(), below, true).Shape();
        return UniteSolids({WrapShape(BRepPrimAPI_MakePrism(area, normal * (2.0 * reach)).Shape())});
    });
}

Result<Shape> SheetOfPlane(const Plane3& plane, const Shape& body) {
    return Guarded("The plane could not be used for a cut", [&]() -> Out {
        const gp_Pln surface(ToPoint(plane.origin), ToDirection(plane.normal));
        Bnd_Box box;
        BRepBndLib::Add(UnwrapShape(body), box);
        box.Add(surface.Location());
        const double size = 2.0 * std::sqrt(box.SquareExtent()) + 1.0;
        return Out::Success(WrapShape(BRepBuilderAPI_MakeFace(surface, -size, size, -size, size).Face()));
    });
}

Result<Shape> SheetOfCurves(const std::vector<ProfileCurve>& curves, const Plane3& plane, const Shape& body) {
    return Guarded("The lines could not be used for a cut", [&]() -> Out {
        TopoDS_Shape lines;
        if (const auto open = Lengthen(curves, plane, body)) {
            lines = open.value.longer;
        } else {
            TopoDS_Compound all;
            BRep_Builder().MakeCompound(all);
            for (const auto& curve : curves) {
                if (const TopoDS_Edge edge = MakeCurveEdge(curve, plane); !edge.IsNull()) {
                    BRep_Builder().Add(all, edge);
                }
            }
            lines = all;
        }
        if (SubShapes(lines, TopAbs_EDGE).IsEmpty()) {
            return Out::Failure("The sketch has no lines to cut with");
        }
        Bnd_Box box;
        BRepBndLib::Add(UnwrapShape(body), box);
        BRepBndLib::Add(lines, box);
        const gp_Vec reach = gp_Vec(ToDirection(plane.normal)) * (2.0 * std::sqrt(box.SquareExtent()) + 1.0);
        gp_Trsf below;
        below.SetTranslation(-reach);
        return Out::Success(WrapShape(
            BRepPrimAPI_MakePrism(BRepBuilderAPI_Transform(lines, below, true).Shape(), reach * 2.0).Shape()));
    });
}

Result<std::vector<PathPoint>> PointsAlong(const Shape& path, int count, double spacing) {
    using Points = Result<std::vector<PathPoint>>;
    return Guarded("The path could not be divided", [&]() -> Points {
        if (count < 2 || spacing < 0.0) {
            return Points::Failure("A pattern along a path needs at least two copies");
        }
        const BRepAdaptor_CompCurve curve(TopoDS::Wire(UnwrapShape(path)));
        const double length = GCPnts_AbscissaPoint::Length(curve);
        const bool closed = curve.Value(curve.FirstParameter()).Distance(curve.Value(curve.LastParameter())) < kNear;
        const double step = spacing > 0.0 ? spacing : length / (closed ? count : count - 1);
        if (step * (count - 1) > length + kNear) {
            return Points::Failure("The path is too short for this many copies at this spacing");
        }
        std::vector<PathPoint> out;
        for (int i = 0; i < count; ++i) {
            const GCPnts_AbscissaPoint at(curve, std::min(step * i, length), curve.FirstParameter());
            gp_Pnt p;
            gp_Vec d;
            curve.D1(at.Parameter(), p, d);
            d.Normalize();
            out.push_back({{p.X(), p.Y(), p.Z()}, {d.X(), d.Y(), d.Z()}});
        }
        return Points::Success(std::move(out));
    });
}

} // namespace spark3d::kernel
