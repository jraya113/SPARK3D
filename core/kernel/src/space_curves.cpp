#include "spark3d/kernel/space_curves.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepProj_Projection.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom2d_Line.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAbs_Shape.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_HArray1.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using Edges = NCollection_HSequence<TopoDS_Shape>;
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kJoin = 1.0e-4; // Ends that are this near belong together

Vec3 ToVec3(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

Out Wires(const Handle(Edges)& edges, const char* empty) {
    if (edges->IsEmpty()) {
        return Out::Failure(empty);
    }
    const auto wires = ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, kJoin, false);
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    for (int i = 1; i <= wires->Length(); ++i) {
        builder.Add(all, wires->Value(i));
    }
    return Out::Success(WrapShape(all));
}

Handle(Edges) EdgesOf(const TopoDS_Shape& shape) {
    Handle(Edges) edges = new Edges();
    const ShapeMap all = SubShapes(shape, TopAbs_EDGE);
    for (int i = 1; i <= all.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(all.FindKey(i));
        if (!BRep_Tool::Degenerated(edge)) {
            BRepLib::BuildCurve3d(edge);
            edges->Append(CopyOf(edge).Oriented(TopAbs_FORWARD));
        }
    }
    return edges;
}

Out SmoothCurve(const SpaceLine& line, TopoDS_Edge& edge) {
    std::vector<gp_Pnt> points;
    for (const auto& p : line.points) {
        points.push_back(ToPoint(p));
    }
    const bool isClosed = points.size() > 3 && points.front().Distance(points.back()) < kNear;
    if (isClosed) {
        points.pop_back();
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (points[i].Distance(points[i - 1]) < kNear) {
            return Out::Failure("Two points of a spline lie at the same place");
        }
    }
    const Handle(NCollection_HArray1<gp_Pnt>) places = new NCollection_HArray1<gp_Pnt>(1, static_cast<int>(points.size()));
    for (std::size_t i = 0; i < points.size(); ++i) {
        places->SetValue(static_cast<int>(i) + 1, points[i]);
    }
    GeomAPI_Interpolate through(places, isClosed, kNear);
    if (!isClosed && (line.startDirection || line.endDirection)) {
        NCollection_Array1<gp_Vec> tangents(1, places->Length());
        const Handle(NCollection_HArray1<bool>) used = new NCollection_HArray1<bool>(1, places->Length());
        used->Init(false);
        tangents.Init(gp_Vec(1.0, 0.0, 0.0));
        const auto set = [&](int at, const std::optional<Vec3>& direction) {
            if (direction) {
                tangents.SetValue(at, gp_Vec(ToDirection(*direction)));
                used->SetValue(at, true);
            }
        };
        set(1, line.startDirection);
        set(places->Length(), line.endDirection);
        through.Load(tangents, used);
    }
    through.Perform();
    if (!through.IsDone()) {
        return Out::Failure("No smooth curve runs through these points");
    }
    edge = BRepBuilderAPI_MakeEdge(through.Curve()).Edge();
    return Out::Success({});
}

/// The place on some faces that is nearest to a point, if the way there meets the face at a right angle.
struct Nearest {
    int face = 0; // From 1. 0 when there is none
    gp_Pnt at;
};
Nearest NearestOn(const TopoDS_Shape& onto, const ShapeMap& faces, const gp_Pnt& from) {
    const BRepExtrema_DistShapeShape shortest(BRepBuilderAPI_MakeVertex(from).Vertex(), onto);
    for (int k = 1; shortest.IsDone() && k <= shortest.NbSolution(); ++k) {
        if (shortest.SupportTypeShape2(k) == BRepExtrema_IsInFace) {
            return {faces.FindIndex(shortest.SupportOnShape2(k)), shortest.PointOnShape2(k)};
        }
    }
    return {};
}

/// Adds the curve that the nearest places on the faces form. Open CASCADE has a projection of its own, but it
/// silently loses a part when a curve leaves a face and comes back.
void LayNearest(const TopoDS_Edge& edge, const TopoDS_Shape& onto, Edges& out) {
    const BRepAdaptor_Curve source(edge);
    const double first = source.FirstParameter();
    const double last = source.LastParameter();
    const ShapeMap faces = SubShapes(onto, TopAbs_FACE);
    const auto place = [&](double t) { return NearestOn(onto, faces, source.Value(first + (last - first) * t)); };
    constexpr int kMostSteps = 1024;
    for (int steps = 64;; steps *= 2) {
        std::vector<Nearest> middles;
        std::vector<std::vector<gp_Pnt>> runs;
        bool isGood = true;
        const auto finish = [&](std::vector<gp_Pnt>& run) {
            run.erase(std::unique(run.begin(), run.end(), [](const auto& a, const auto& b) { return a.Distance(b) < kNear; }), run.end());
            if (run.size() > 1) {
                runs.push_back(std::move(run));
            }
            run.clear();
        };
        std::vector<gp_Pnt> run;
        Nearest before = place(0.0);
        if (before.face > 0) {
            run.push_back(before.at);
        }
        for (int i = 1; i <= steps; ++i) {
            const Nearest now = place(static_cast<double>(i) / steps);
            if (now.face == before.face) {
                middles.push_back(now.face > 0 ? place((i - 0.5) / steps) : Nearest{});
            } else {
                // Where the curve changes to another face.
                double low = static_cast<double>(i - 1) / steps;
                double high = static_cast<double>(i) / steps;
                Nearest end = before;
                Nearest start = now;
                for (int k = 0; k < 40; ++k) {
                    const double middle = 0.5 * (low + high);
                    const Nearest probe = place(middle);
                    if (probe.face == before.face) {
                        low = middle;
                        end = probe;
                    } else {
                        high = middle;
                        start = probe.face == now.face ? probe : start;
                    }
                }
                if (before.face > 0) {
                    run.push_back(end.at);
                }
                finish(run);
                if (now.face > 0) {
                    run.push_back(start.at);
                }
            }
            if (now.face > 0) {
                run.push_back(now.at);
            }
            before = now;
        }
        finish(run);
        std::vector<TopoDS_Edge> made;
        for (const auto& points : runs) {
            SpaceLine line{{}, true};
            const gp_Vec whole(points.front(), points.back());
            const bool isFlat = whole.Magnitude() > kNear && std::ranges::all_of(points, [&](const auto& p) {
                return gp_Lin(points.front(), gp_Dir(whole)).Distance(p) < kNear;
            });
            if (isFlat) {
                made.push_back(BRepBuilderAPI_MakeEdge(points.front(), points.back()).Edge());
                continue;
            }
            for (const auto& p : points) {
                line.points.push_back(ToVec3(p));
            }
            TopoDS_Edge smooth;
            if (SmoothCurve(line, smooth)) {
                made.push_back(smooth);
            } else {
                isGood = false;
            }
        }
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        for (const auto& each : made) {
            builder.Add(all, each);
        }
        // Between the points, the new curve must still lie on the face.
        for (std::size_t i = 0; isGood && !made.empty() && i < middles.size(); ++i) {
            if (middles[i].face > 0) {
                const BRepExtrema_DistShapeShape gap(BRepBuilderAPI_MakeVertex(middles[i].at).Vertex(), all);
                isGood = gap.IsDone() && gap.Value() < 1.0e-4;
            }
        }
        if (isGood || steps >= kMostSteps) {
            for (const auto& each : made) {
                out.Append(each);
            }
            return;
        }
    }
}

/// A straight line whose ends move inward where it runs into a bend.
struct Straight {
    gp_Pnt a;
    gp_Pnt b;
    double cutA = 0.0;
    double cutB = 0.0;
};

} // namespace

Result<Shape> MakeSpaceCurves(const std::vector<SpaceLine>& lines, const std::vector<SpaceBend>& bends) {
    return Guarded("The lines could not be built", [&]() -> Out {
        Handle(Edges) edges = new Edges();
        std::vector<Straight> straight;
        for (const auto& line : lines) {
            if (line.points.size() < 2) {
                return Out::Failure("A line needs two points");
            }
            if (line.smooth) {
                TopoDS_Edge edge;
                if (const auto made = SmoothCurve(line, edge); !made) {
                    return made;
                }
                edges->Append(edge);
                continue;
            }
            const Straight one{ToPoint(line.points.front()), ToPoint(line.points.back())};
            if (one.a.Distance(one.b) < kNear) {
                return Out::Failure("A line starts and ends at the same point");
            }
            straight.push_back(one);
        }
        for (const auto& bend : bends) {
            const gp_Pnt corner = ToPoint(bend.at);
            std::vector<std::pair<Straight*, bool>> sides; // With true where the line ends at the corner
            for (auto& line : straight) {
                if (line.a.Distance(corner) < kNear || line.b.Distance(corner) < kNear) {
                    sides.emplace_back(&line, line.b.Distance(corner) < kNear);
                }
            }
            if (sides.size() != 2 || bend.radius <= 0.0) {
                return Out::Failure("A bend needs a radius, and a point where exactly two straight lines meet");
            }
            const auto away = [&](std::size_t i) {
                return gp_Dir(gp_Vec(corner, sides[i].second ? sides[i].first->a : sides[i].first->b));
            };
            const gp_Dir first = away(0);
            const gp_Dir second = away(1);
            const double half = 0.5 * first.Angle(second);
            if (half > 0.5 * std::numbers::pi - 1.0e-6) {
                continue; // They run straight on, so there is nothing to round.
            }
            if (half < 1.0e-6) {
                return Out::Failure("Two lines lie on each other, so there is no room for a bend");
            }
            const double cut = bend.radius / std::tan(half);
            for (auto& [line, atEnd] : sides) {
                (atEnd ? line->cutB : line->cutA) = cut;
            }
            const gp_Dir middle(gp_Vec(first) + gp_Vec(second));
            const double inward = bend.radius / std::sin(half) - bend.radius;
            const GC_MakeArcOfCircle arc(corner.Translated(gp_Vec(first) * cut), corner.Translated(gp_Vec(middle) * inward),
                                         corner.Translated(gp_Vec(second) * cut));
            if (!arc.IsDone()) {
                return Out::Failure("The bend could not be built");
            }
            edges->Append(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
        }
        for (const auto& line : straight) {
            const double length = line.a.Distance(line.b);
            const double left = length - line.cutA - line.cutB;
            if (left < -kNear) {
                return Out::Failure("A bend is too large for its lines. Make its radius smaller");
            }
            if (left < kNear) {
                continue; // Two bends follow each other without a straight part.
            }
            const gp_Vec along(gp_Dir(gp_Vec(line.a, line.b)));
            edges->Append(BRepBuilderAPI_MakeEdge(line.a.Translated(along * line.cutA), line.b.Translated(along * -line.cutB)).Edge());
        }
        return Wires(edges, "The sketch is empty");
    });
}

Result<Shape> MakeHelixCurve(const HelixSpec& helix, double radius, double startDegrees) {
    return Guarded("The helix could not be built", [&]() -> Out {
        if (radius <= 0.0 || helix.turns < 1.0e-3 || helix.turns > 1000.0) {
            return Out::Failure("A helix needs a radius, and between 0.001 and 1000 turns");
        }
        if (std::abs(helix.pitch) < 1.0e-6 || std::abs(helix.taperDegrees) >= 89.0) {
            return Out::Failure("A helix needs a pitch, and a taper below 89 degrees");
        }
        const double slope = helix.taperDegrees * kRadians;
        if (radius + std::abs(helix.pitch) * helix.turns * std::tan(slope) < 1.0e-6) {
            return Out::Failure("The taper makes the helix run into its axis");
        }
        gp_Dir up = ToDirection(helix.axis.direction);
        if (helix.pitch < 0.0) {
            up.Reverse();
        }
        gp_Ax3 frame(ToPoint(helix.axis.origin), up);
        frame.Rotate(gp_Ax1(frame.Location(), up), startDegrees * kRadians);
        Handle(Geom_Surface) surface;
        if (std::abs(slope) < 1.0e-9) {
            surface = new Geom_CylindricalSurface(frame, radius);
        } else {
            surface = new Geom_ConicalSurface(frame, slope, radius);
        }
        const double around = 2.0 * std::numbers::pi * helix.turns * (helix.leftHanded ? -1.0 : 1.0);
        const double along = std::abs(helix.pitch) * helix.turns / std::cos(slope);
        const Handle(Geom2d_Line) line = new Geom2d_Line(gp_Pnt2d(0.0, 0.0), gp_Dir2d(around, along));
        const TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(line, surface, 0.0, std::hypot(around, along)).Edge();
        BRepLib::BuildCurves3d(edge);
        Handle(Edges) edges = new Edges();
        edges->Append(edge);
        return Wires(edges, "");
    });
}

Result<Shape> FacesOf(const Shape& body, const std::vector<int>& faces) {
    return Guarded("The faces could not be read", [&]() -> Out {
        const ShapeMap all = SubShapes(UnwrapShape(body), TopAbs_FACE);
        TopoDS_Compound chosen;
        BRep_Builder builder;
        builder.MakeCompound(chosen);
        for (const int face : faces) {
            if (face < 0 || face >= all.Extent()) {
                return Out::Failure("Face not found");
            }
            builder.Add(chosen, all.FindKey(face + 1));
        }
        return faces.empty() ? Out::Failure("Select at least one face") : Out::Success(WrapShape(chosen));
    });
}

Result<Shape> PlaneAcross(const Plane3& plane, const Shape& body) {
    return Guarded("The plane could not be used", [&]() -> Out {
        Bnd_Box box;
        BRepBndLib::Add(UnwrapShape(body), box);
        if (box.IsVoid()) {
            return Out::Failure("The body is empty");
        }
        const gp_Pnt low = box.CornerMin();
        const gp_Pnt high = box.CornerMax();
        const gp_Pnt middle = low.Translated(gp_Vec(low, high) * 0.5);
        const gp_Dir normal = ToDirection(plane.normal);
        const double height = gp_Vec(ToPoint(plane.origin), middle).Dot(gp_Vec(normal));
        const double size = low.Distance(high) + 1.0;
        return Out::Success(WrapShape(
            BRepBuilderAPI_MakeFace(gp_Pln(middle.Translated(gp_Vec(normal) * -height), normal), -size, size, -size, size).Face()));
    });
}

Result<Shape> ProjectOnFaces(const Shape& curves, const Shape& body, const std::vector<int>& faces,
                             CurveProjection how, const Vec3& direction) {
    return Guarded("The curve could not be laid on the faces", [&]() -> Out {
        const auto target = FacesOf(body, faces);
        if (!target) {
            return target;
        }
        const TopoDS_Shape onto = CopyOf(UnwrapShape(target.value));
        const TopoDS_Shape source = CopyOf(UnwrapShape(curves));
        const char* missed = "The curve does not meet the selected faces";
        Bnd_Box box;
        BRepBndLib::Add(source, box);
        BRepBndLib::Add(onto, box);
        const double reach = 2.0 * std::sqrt(box.SquareExtent()) + 1.0;

        Handle(Edges) found = new Edges();
        const auto keep = [&](const TopoDS_Shape& projected, const auto& isWanted) {
            const Handle(Edges) edges = EdgesOf(projected);
            for (int i = 1; i <= edges->Length(); ++i) {
                const BRepAdaptor_Curve curve(TopoDS::Edge(edges->Value(i)));
                if (isWanted(curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())))) {
                    found->Append(edges->Value(i));
                }
            }
        };
        /// How far away the source lies from `p` in this direction, or against it.
        const auto cameFrom = [&](const gp_Pnt& p, const gp_Dir& along) -> std::optional<double> {
            const gp_Vec whole = gp_Vec(along) * reach;
            const TopoDS_Edge ray = BRepBuilderAPI_MakeEdge(p.Translated(whole.Reversed()), p.Translated(whole)).Edge();
            const BRepExtrema_DistShapeShape back(ray, source);
            if (!back.IsDone() || back.NbSolution() < 1 || back.Value() > 0.01) {
                return std::nullopt;
            }
            double away = reach;
            for (int k = 1; k <= back.NbSolution(); ++k) {
                const double at = gp_Vec(p, back.PointOnShape1(k)).Dot(gp_Vec(along));
                away = std::abs(at) < std::abs(away) ? at : away;
            }
            return away;
        };
        if (how == CurveProjection::ClosestPoint) {
            const ShapeMap edges = SubShapes(source, TopAbs_EDGE);
            for (int i = 1; i <= edges.Extent(); ++i) {
                LayNearest(TopoDS::Edge(edges.FindKey(i)), onto, *found);
            }
            return Wires(found, missed);
        }
        const ShapeMap wires = SubShapes(source, TopAbs_WIRE);
        const gp_Dir along = ToDirection(direction);
        IntCurvesFace_ShapeIntersector rays;
        rays.Load(onto, kNear);
        for (int w = 1; w <= wires.Extent(); ++w) {
            for (BRepProj_Projection hits(TopoDS::Wire(wires.FindKey(w)), onto, along); hits.More(); hits.Next()) {
                keep(hits.Current(), [&](const gp_Pnt& p) {
                    const auto away = cameFrom(p, along);
                    if (!away) {
                        return false;
                    }
                    // Another face in between hides this one.
                    rays.Perform(gp_Lin(p, along), std::min(0.0, *away), std::max(0.0, *away));
                    for (int k = 1; k <= rays.NbPnt(); ++k) {
                        const double at = std::abs(rays.WParameter(k));
                        if (at > 1.0e-3 && at < std::abs(*away) - 1.0e-3) {
                            return false;
                        }
                    }
                    return true;
                });
            }
        }
        return Wires(found, missed);
    });
}

Result<Shape> CrossingCurves(const Shape& a, const Shape& b) {
    return Guarded("The crossing curve could not be found", [&]() -> Out {
        BRepAlgoAPI_Section section(CopyOf(UnwrapShape(a)), CopyOf(UnwrapShape(b)), false);
        section.Approximation(true);
        section.Build();
        if (!section.IsDone()) {
            return Out::Failure("The crossing curve could not be found");
        }
        return Wires(EdgesOf(section.Shape()), "The two do not cross each other");
    });
}

Result<Shape> AsPath(const Shape& curves) {
    return Guarded("The path could not be built", [&]() -> Out { return ChainOf(EdgesOf(UnwrapShape(curves))); });
}

Result<Vec3> PointOnEdge(const Shape& body, int edge, double fraction) {
    using Point = Result<Vec3>;
    return Guarded("The point could not be found", [&]() -> Point {
        const ShapeMap all = SubShapes(UnwrapShape(body), TopAbs_EDGE);
        if (edge < 0 || edge >= all.Extent() || BRep_Tool::Degenerated(TopoDS::Edge(all.FindKey(edge + 1)))) {
            return Point::Failure("Edge not found");
        }
        const BRepAdaptor_Curve curve(TopoDS::Edge(all.FindKey(edge + 1).Oriented(TopAbs_FORWARD)));
        const double length = GCPnts_AbscissaPoint::Length(curve);
        const GCPnts_AbscissaPoint at(curve, length * std::clamp(fraction, 0.0, 1.0), curve.FirstParameter());
        return at.IsDone() ? Point::Success(ToVec3(curve.Value(at.Parameter()))) : Point::Failure("The point could not be found");
    });
}

std::vector<std::vector<Vec3>> SampleEdges(const Shape& curves) {
    std::vector<std::vector<Vec3>> lines;
    if (curves.IsNull()) {
        return lines;
    }
    const ShapeMap all = SubShapes(UnwrapShape(curves), TopAbs_EDGE);
    for (int i = 1; i <= all.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(all.FindKey(i)));
        const double first = curve.FirstParameter();
        const double last = curve.LastParameter();
        int pieces = 1;
        if (curve.GetType() != GeomAbs_Line) {
            // The direction at many places tells how often the curve turns.
            constexpr int kLook = 200;
            double turn = 0.0;
            gp_Vec before;
            for (int k = 0; k <= kLook; ++k) {
                gp_Pnt p;
                gp_Vec d;
                curve.D1(first + (last - first) * k / kLook, p, d);
                if (k > 0 && d.Magnitude() > 1.0e-12 && before.Magnitude() > 1.0e-12) {
                    turn += before.Angle(d);
                }
                before = d;
            }
            pieces = std::clamp(static_cast<int>(turn / (5.0 * kRadians)) + 1, 16, 4000);
        }
        std::vector<Vec3> line;
        for (int k = 0; k <= pieces; ++k) {
            line.push_back(ToVec3(curve.Value(first + (last - first) * k / pieces)));
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

double LengthOf(const Shape& curves) {
    if (curves.IsNull()) {
        return 0.0;
    }
    double length = 0.0;
    const ShapeMap all = SubShapes(UnwrapShape(curves), TopAbs_EDGE);
    for (int i = 1; i <= all.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(all.FindKey(i));
        if (!BRep_Tool::Degenerated(edge)) {
            // BRepGProp::LinearProperties takes too few places on a curve that speeds up and slows down.
            length += GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(edge), 1.0e-7);
        }
    }
    return length;
}

Result<Shape> PatchCurve(const Shape& curves) {
    return Guarded("The patch could not be made", [&]() -> Out {
        const auto path = AsPath(curves);
        const char* notClosed = "The lines do not form a closed loop";
        if (!path) {
            return Out::Failure(notClosed);
        }
        const TopoDS_Wire wire = TopoDS::Wire(UnwrapShape(path.value));
        const WireEnds ends = EndsOf(wire);
        if (ends.start.Distance(ends.end) > kJoin) {
            return Out::Failure(notClosed);
        }
        const BRepBuilderAPI_MakeFace flat(wire, true);
        TopoDS_Shape made;
        if (flat.IsDone()) {
            made = flat.Face();
        } else {
            BRepOffsetAPI_MakeFilling filling;
            for (BRepTools_WireExplorer it(wire); it.More(); it.Next()) {
                filling.Add(it.Current(), GeomAbs_C0);
            }
            filling.Build();
            if (!filling.IsDone() || filling.G0Error() > 0.01) {
                return Out::Failure("No patch fits into these lines");
            }
            made = filling.Shape();
        }
        return BRepCheck_Analyzer(made, true).IsValid() ? Out::Success(WrapShape(made)) : Out::Failure("The loop crosses itself");
    });
}

} // namespace spark3d::kernel
