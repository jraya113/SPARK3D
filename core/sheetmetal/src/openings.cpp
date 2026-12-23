#include "sheet_development.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

gp_Pnt ToPoint(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}

gp_Vec ToVector(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}

/// Where the line through `point` along `way` meets the face, as close to `point` as possible.
std::optional<gp_Pnt> Meet(const TopoDS_Face& face, const gp_Pnt& point, const gp_Dir& way) {
    IntCurvesFace_ShapeIntersector hits;
    hits.Load(face, 1.0e-6);
    hits.Perform(gp_Lin(point, way), -1.0e6, 1.0e6);
    std::optional<gp_Pnt> best;
    for (int i = 1; hits.IsDone() && i <= hits.NbPnt(); ++i) {
        if (!best || point.Distance(hits.Pnt(i)) < point.Distance(*best)) {
            best = hits.Pnt(i);
        }
    }
    return best;
}

TopoDS_Shape Slot(const gp_Pnt& from, const gp_Pnt& to, const gp_Vec& across, const gp_Vec& depth) {
    BRepBuilderAPI_MakePolygon ring(from.Translated(across), to.Translated(across), to.Translated(-across),
                                    from.Translated(-across), true);
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(), depth).Shape();
}

/// The end of a wall: its flat part between the two sides of the sheet.
struct WallEnd {
    gp_Pnt point;   // On the first side
    gp_Vec forward; // Out of the end
    gp_Vec side;    // Out of the first side
    double thickness = 0.0;
    TopoDS_Face flat;
};

kernel::Result<WallEnd> ReadWallEnd(const TopoDS_Solid& solid, int index) {
    using Out = kernel::Result<WallEnd>;
    const char* const kNotAnEnd = "Select the narrow side face at the end of each wall";
    const ShapeMap faces = SubShapes(solid, TopAbs_FACE);
    if (index < 0 || index >= faces.Extent()) {
        return Out::Failure("Face not found");
    }
    const TopoDS_Face face = TopoDS::Face(faces(index + 1));
    const auto inside = PointInside(face);
    if (!inside || BRepAdaptor_Surface(face, false).GetType() != GeomAbs_Plane) {
        return Out::Failure(kNotAnEnd);
    }
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    struct Side {
        gp_Pnt from;
        gp_Pnt to;
        gp_Vec normal;
    };
    std::vector<Side> sides;
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges(i)));
        if (curve.GetType() != GeomAbs_Line) {
            continue;
        }
        const gp_Pnt from = curve.Value(curve.FirstParameter());
        const gp_Pnt to = curve.Value(curve.LastParameter());
        for (const auto& owner : owners.FindFromKey(edges(i))) {
            if (owner.IsSame(face) || BRepAdaptor_Surface(TopoDS::Face(owner), false).GetType() != GeomAbs_Plane) {
                continue;
            }
            const auto normal = NormalAt(TopoDS::Face(owner), from.Translated(gp_Vec(from, to) * 0.5));
            if (normal && normal->IsNormal(inside->normal, kAngleTolerance)) {
                sides.push_back({from, to, gp_Vec(*normal)});
            }
        }
    }
    // The sides of the sheet are the closest pair that looks away from each other. Of several such
    // pairs the longest counts.
    std::optional<WallEnd> best;
    double bestLength = 0.0;
    for (std::size_t i = 0; i < sides.size(); ++i) {
        for (std::size_t j = i + 1; j < sides.size(); ++j) {
            const Side& a = sides[i];
            const Side& b = sides[j];
            const double thickness = -gp_Vec(a.from, b.from).Dot(a.normal);
            if (!a.normal.IsOpposite(b.normal, kAngleTolerance) || thickness < kLengthTolerance) {
                continue;
            }
            const gp_Vec along = gp_Vec(a.from, a.to).Normalized();
            double b1 = gp_Vec(a.from, b.from).Dot(along);
            double b2 = gp_Vec(a.from, b.to).Dot(along);
            if (b1 > b2) {
                std::swap(b1, b2);
            }
            const double low = std::max(0.0, b1);
            const double high = std::min(a.from.Distance(a.to), b2);
            if (high - low < kLengthTolerance ||
                (best && (thickness > best->thickness + kLengthTolerance ||
                          (thickness > best->thickness - kLengthTolerance && high - low < bestLength)))) {
                continue;
            }
            WallEnd end;
            end.point = a.from.Translated(along * low);
            end.forward = gp_Vec(inside->normal);
            end.side = a.normal;
            end.thickness = thickness;
            const gp_Pnt tip = a.from.Translated(along * high);
            const gp_Vec back = a.normal * -thickness;
            BRepBuilderAPI_MakePolygon ring(end.point, tip, tip.Translated(back), end.point.Translated(back), true);
            end.flat = BRepBuilderAPI_MakeFace(ring.Wire(), true).Face();
            best = end;
            bestLength = high - low;
        }
    }
    return best ? Out::Success(*best) : Out::Failure(kNotAnEnd);
}

/// Lengthens the wall up to a plane. Fails when the wall reaches it already or never.
TopoDS_Shape Lengthen(const WallEnd& end, const gp_Pnt& onPlane, const gp_Vec& planeNormal, double size) {
    const double slope = planeNormal.Dot(end.forward);
    if (std::abs(slope) < 0.05) {
        return {};
    }
    const gp_Vec behind = slope > 0.0 ? planeNormal : -planeNormal; // Away from the wall
    double longest = 0.0;
    const ShapeMap corners = SubShapes(end.flat, TopAbs_EDGE);
    for (int i = 1; i <= corners.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(corners(i)));
        const double way =
            gp_Vec(curve.Value(curve.FirstParameter()), onPlane).Dot(behind) / behind.Dot(end.forward);
        longest = std::max(longest, way);
    }
    if (longest < kLengthTolerance || longest > size) {
        return {};
    }
    const TopoDS_Shape bar = BRepPrimAPI_MakePrism(end.flat, end.forward * longest).Shape();
    return CutAway(bar, HalfSpace(onPlane, gp_Dir(behind), 2.0 * size));
}

} // namespace

kernel::Result<double> SheetMetalEngine::SheetThickness(const kernel::Shape& sheet) {
    using Out = kernel::Result<double>;
    const auto development = Develop(sheet, {});
    return development ? Out::Success(development.value->thickness) : Out::Failure(development.error);
}

kernel::Result<kernel::Shape> SheetMetalEngine::RipTool(const kernel::Shape& sheet, const RipSpec& spec) {
    using Out = kernel::Result<kernel::Shape>;
    if (spec.gapMm <= 0.0) {
        return Out::Failure("The gap must be larger than zero");
    }
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    const ShapeMap faces = SubShapes(solid, TopAbs_FACE);
    if (spec.face < 0 || spec.face >= faces.Extent()) {
        return Out::Failure("Face not found");
    }
    return Guarded("The rip could not be made", [&] {
        const TopoDS_Face face = TopoDS::Face(faces(spec.face + 1));
        const bool isFlat = BRepAdaptor_Surface(face, false).GetType() == GeomAbs_Plane;
        const gp_Vec normal = ToVector(spec.plane.normal);
        const gp_Vec x = ToVector(spec.plane.xDir);
        const gp_Vec y = normal.Crossed(x);
        const auto place = [&](const kernel::Vec2& p) {
            return ToPoint(spec.plane.origin).Translated(x * p.u + y * p.v);
        };
        const double half = 0.5 * spec.gapMm;
        std::vector<TopoDS_Shape> slots;
        for (const auto& line : spec.lines) {
            if (line.kind != kernel::SketchCurveKind::Line && line.kind != kernel::SketchCurveKind::Arc) {
                return Out::Failure("A rip can only follow lines and arcs");
            }
            const bool isArc = line.kind == kernel::SketchCurveKind::Arc;
            const auto points = kernel::SampleCurve(line, 2);
            if (points.size() < 2 || (isArc && points.size() < 3)) {
                continue;
            }
            const gp_Pnt from = place(points.front());
            const gp_Pnt to = place(points.back());
            const auto hit = Meet(face, isArc ? place(points[points.size() / 2]) : from.Translated(gp_Vec(from, to) * 0.5),
                                  gp_Dir(normal));
            const auto out = hit ? NormalAt(face, *hit) : std::nullopt;
            if (!out) {
                return Out::Failure("A line of the sketch does not lie over the face");
            }
            const double depth = MaterialDepth(solid, *hit, out->Reversed());
            // On a round wall the slot starts above the wall and ends below it.
            const double spare = isFlat ? 0.0 : 0.25 * depth + half;
            const gp_Vec up(*out);
            const auto drop = [&](const gp_Pnt& p) { return p.Translated(up * (gp_Vec(p, *hit).Dot(up) + spare)); };
            const gp_Vec through = up * -(depth + 2.0 * spare);
            if (!isArc) {
                const gp_Pnt a = drop(from);
                const gp_Pnt b = drop(to);
                if (a.Distance(b) < kLengthTolerance) {
                    continue;
                }
                // Half the gap longer at both ends, so that a slanted rip opens the border completely
                const gp_Vec along = gp_Vec(a, b).Normalized() * half;
                slots.push_back(Slot(a.Translated(-along), b.Translated(along), up.Crossed(along), through));
                continue;
            }
            if (!isFlat || !out->IsParallel(gp_Dir(normal), kAngleTolerance)) {
                return Out::Failure("An arc can only be cut into a flat face, from a sketch parallel to it");
            }
            const gp_Pnt center = drop(place(line.points[0]));
            const gp_Pnt a = drop(from);
            const gp_Pnt middle = drop(place(points[points.size() / 2]));
            const gp_Pnt b = drop(to);
            const double radius = center.Distance(a);
            if (radius <= half + kLengthTolerance) {
                return Out::Failure("An arc of the rip is too small for its gap");
            }
            const auto at = [&](const gp_Pnt& p, double r) {
                return center.Translated(gp_Vec(center, p).Normalized() * r);
            };
            const auto arc = [&](double r) {
                return BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(at(a, r), at(middle, r), at(b, r)).Value()).Edge();
            };
            BRepBuilderAPI_MakeWire ring;
            ring.Add(arc(radius + half));
            ring.Add(BRepBuilderAPI_MakeEdge(at(b, radius + half), at(b, radius - half)).Edge());
            ring.Add(arc(radius - half));
            ring.Add(BRepBuilderAPI_MakeEdge(at(a, radius - half), at(a, radius + half)).Edge());
            slots.push_back(
                BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(), through).Shape());
        }
        const TopoDS_Shape tool = JoinAll(slots);
        return tool.IsNull() ? Out::Failure("The sketch has no line for the rip")
                             : Out::Success(kernel::FromOcctShape(tool));
    });
}

kernel::Result<EdgeFold> SheetMetalEngine::CloseCorner(const kernel::Shape& sheet, const CornerSpec& spec) {
    using Out = kernel::Result<EdgeFold>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    if (solid.IsNull()) {
        return Out::Failure("Only a body that is one solid piece has corners to close");
    }
    if (spec.firstFace == spec.secondFace) {
        return Out::Failure("Select two different faces");
    }
    if (spec.gapMm < 0.0 || spec.overlap < 0.0 || spec.overlap > 1.0) {
        return Out::Failure("The gap cannot be negative, and the overlap is from 0 to 100 percent");
    }
    return Guarded("The corner could not be closed", [&] {
        const auto readA = ReadWallEnd(solid, spec.firstFace);
        const auto readB = ReadWallEnd(solid, spec.secondFace);
        if (!readA || !readB) {
            return Out::Failure(readA ? readB.error : readA.error);
        }
        WallEnd a = readA.value;
        WallEnd b = readB.value;
        if (a.side.IsParallel(b.side, 0.05)) {
            return Out::Failure("The two walls are parallel and never meet");
        }
        // From here on, `side` looks out of the corner.
        const auto turnOut = [](WallEnd& wall, const WallEnd& other) {
            if (wall.side.Dot(other.forward) < 0.0) {
                wall.point.Translate(wall.side * -wall.thickness);
                wall.side.Reverse();
            }
        };
        turnOut(a, b);
        turnOut(b, a);

        const double size = ReachOf(solid);
        TopoDS_Shape longerA;
        TopoDS_Shape longerB;
        if (spec.kind == CornerKind::Miter) {
            const gp_Vec corner = a.side.Crossed(b.side).Normalized();
            // Where the outer sides meet, and where the inner ones do
            const auto cross = [&](double insetA, double insetB) {
                const gp_Pnt onA = a.point.Translated(a.side * -insetA);
                const gp_Pnt onB = b.point.Translated(b.side * -insetB);
                const gp_Vec way = corner.Crossed(a.side);
                return onA.Translated(way * (gp_Vec(onA, onB).Dot(b.side) / way.Dot(b.side)));
            };
            const gp_Pnt outer = cross(0.0, 0.0);
            gp_Vec across = corner.Crossed(gp_Vec(cross(a.thickness, b.thickness), outer)).Normalized();
            if (across.Dot(a.forward) < 0.0) {
                across.Reverse();
            }
            longerA = Lengthen(a, outer.Translated(across * (-0.5 * spec.gapMm)), across, size);
            longerB = Lengthen(b, outer.Translated(across * (0.5 * spec.gapMm)), across, size);
        } else {
            const bool firstOver = spec.kind == CornerKind::FirstOverSecond;
            const WallEnd& over = firstOver ? a : b;
            const WallEnd& under = firstOver ? b : a;
            const TopoDS_Shape longerOver =
                Lengthen(over, under.point.Translated(under.side * -((1.0 - spec.overlap) * under.thickness)), under.side, size);
            const TopoDS_Shape longerUnder =
                Lengthen(under, over.point.Translated(over.side * -(over.thickness + spec.gapMm)), over.side, size);
            longerA = firstOver ? longerOver : longerUnder;
            longerB = firstOver ? longerUnder : longerOver;
            // The wall below often ends at the right place already.
            if (!longerOver.IsNull() && longerUnder.IsNull()) {
                return Overlap(solid, longerOver).IsNull() || VolumeOf(Overlap(solid, longerOver)) < 1.0e-6
                           ? Out::Success({{}, kernel::FromOcctShape(longerOver)})
                           : Out::Failure("The longer wall would run into the other one");
            }
        }
        if (longerA.IsNull() || longerB.IsNull()) {
            return Out::Failure("The walls already meet or never meet at this corner");
        }
        const TopoDS_Shape added = JoinAll({longerA, longerB});
        if (added.IsNull() || VolumeOf(added) < kLengthTolerance) {
            return Out::Failure("The walls could not be lengthened");
        }
        if (VolumeOf(Overlap(solid, added)) > 1.0e-6 * VolumeOf(added) + 1.0e-6) {
            return Out::Failure("The longer walls would run into the part");
        }
        return Out::Success({{}, kernel::FromOcctShape(added)});
    });
}

} // namespace spark3d::sheetmetal
