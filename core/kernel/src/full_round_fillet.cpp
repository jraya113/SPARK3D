#include "rounding_parts.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "time_limit.hpp"

#include <BOPAlgo_BuilderSolid.hxx>
#include <BOPAlgo_MakerVolume.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass3d_SolidExplorer.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepTools_History.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Bnd_Box2d.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLib.hxx>
#include <Geom_BoundedSurface.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_ElementarySurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_SurfaceOfLinearExtrusion.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <NCollection_Map.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <gce_MakeCirc.hxx>
#include <math_Gauss.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <numbers>
#include <vector>

// A rounding that takes the place of a whole face between two sides.
namespace spark3d::kernel::rounding {

namespace {

/// What a face or an edge is after a step. Nothing when it is gone.
ShapeList NowOf(const BRepTools_History& step, const TopoDS_Shape& shape) {
    ShapeList now = step.Modified(shape);
    if (now.IsEmpty() && !step.IsRemoved(shape)) {
        now.Append(shape);
    }
    return now;
}

/// Whether a cell of space lies in a body, by a place just inside one of its faces.
bool LiesIn(const TopoDS_Shape& body, const TopoDS_Shape& cell, double depth) {
    for (TopExp_Explorer it(cell, TopAbs_FACE); it.More(); it.Next()) {
        gp_Pnt at;
        gp_Vec alongU;
        gp_Vec alongV;
        double u = 0.0;
        double v = 0.0;
        double parameter = 0.5; // Halfway between two edges of the face
        if (BRepClass3d_SolidExplorer::FindAPointInTheFace(TopoDS::Face(it.Current()), at, u, v, parameter, alongU, alongV)) {
            const gp_Vec inwards =
                alongU.Crossed(alongV).Normalized() * (it.Current().Orientation() == TopAbs_REVERSED ? depth : -depth);
            return BRepClass3d_SolidClassifier(body, at.Translated(inwards), 1.0e-7).State() == TopAbs_IN;
        }
    }
    return false;
}

constexpr const char* kNoRound = "No rounding fits between these sides that touches the middle faces";
constexpr const char* kNoSides = "Select faces of the body for the two sides and other faces between them for the middle";

/// The faces of one side of a full round fillet, or its middle.
struct Wall {
    std::vector<TopoDS_Face> faces;
    std::vector<Handle(ShapeAnalysis_Surface)> surfaces;

    /// The place of the wall nearest to a point, and the direction out of the body there.
    bool Touch(const gp_Pnt& from, gp_Pnt& foot, gp_Vec& outwards) const {
        double best = -1.0;
        for (std::size_t i = 0; i < faces.size(); ++i) {
            const gp_Pnt2d uv = surfaces[i]->ValueOfUV(from, 1.0e-9);
            gp_Pnt at;
            gp_Vec alongU;
            gp_Vec alongV;
            surfaces[i]->Surface()->D1(uv.X(), uv.Y(), at, alongU, alongV);
            const gp_Vec normal = alongU.Crossed(alongV);
            // A face that the place lies off counts only if there is no other
            const bool isOff = faces.size() > 1 && BRepClass_FaceClassifier(faces[i], uv, kNear).State() == TopAbs_OUT;
            const double distance = at.Distance(from) + (isOff ? 1.0e9 : 0.0);
            if (normal.Magnitude() > 1.0e-12 && (best < 0.0 || distance < best)) {
                best = distance;
                foot = at;
                outwards = normal.Normalized() * (faces[i].Orientation() == TopAbs_REVERSED ? -1.0 : 1.0);
            }
        }
        return best >= 0.0;
    }
};

/// A ball that touches both sides and the middle, and the arc of it between the sides.
struct Ball {
    gp_Pnt center;
    double radius = 0.0;
    std::array<gp_Pnt, 3> feet; // On the first side, the middle and the second side
    gp_Ax2 ring;                // Its x axis points to the first side, and the arc turns around its z axis
    double ringRadius = 0.0;
    double turn = 0.0;

    /// Moves the ball until it touches the three walls with its centre in the plane through `on` across `along`.
    /// `sign` is -1 for a ball inside the body.
    bool Roll(const std::array<Wall, 3>& walls, double sign, const gp_Pnt& on, const gp_Vec& along) {
        for (int turnCount = 0; turnCount < 60; ++turnCount) {
            math_Matrix slopes(1, 4, 1, 4, 0.0);
            math_Vector rest(1, 4);
            for (int i = 0; i < 3; ++i) {
                gp_Vec outwards;
                if (!walls[static_cast<std::size_t>(i)].Touch(center, feet[static_cast<std::size_t>(i)], outwards)) {
                    return false;
                }
                rest(i + 1) = gp_Vec(feet[static_cast<std::size_t>(i)], center).Dot(outwards) - sign * radius;
                for (int k = 1; k <= 3; ++k) {
                    slopes(i + 1, k) = outwards.Coord(k);
                }
                slopes(i + 1, 4) = -sign;
            }
            for (int k = 1; k <= 3; ++k) {
                slopes(4, k) = along.Coord(k);
            }
            rest(4) = gp_Vec(on, center).Dot(along);
            if (rest.Norm() < 1.0e-11 * (1.0 + radius)) {
                return radius > kNear && Ring();
            }
            const math_Gauss solver(slopes);
            if (!solver.IsDone()) {
                return false;
            }
            math_Vector step(1, 4);
            solver.Solve(rest, step);
            center.SetXYZ(center.XYZ() - gp_XYZ(step(1), step(2), step(3)));
            radius -= step(4);
        }
        return false;
    }

    /// The poles of the arc: two pieces of a circle.
    [[nodiscard]] Section Poles() const {
        const double weight = std::cos(0.25 * turn);
        Section poles;
        for (int i = 0; i < 5; ++i) {
            const double reach = ringRadius / (i % 2 == 1 ? weight : 1.0);
            const double angle = 0.25 * turn * i;
            const gp_XYZ at = ring.Location().XYZ() + ring.XDirection().XYZ() * (reach * std::cos(angle)) +
                              ring.YDirection().XYZ() * (reach * std::sin(angle));
            poles.push_back({at, i % 2 == 1 ? weight : 1.0});
        }
        return poles;
    }

private:
    /// The circle through the three places where the ball touches.
    bool Ring() {
        if (gp_Vec(feet[0], feet[1]).Crossed(gp_Vec(feet[0], feet[2])).Magnitude() < 1.0e-9 * radius * radius) {
            return false;
        }
        const gp_Circ circle = gce_MakeCirc(feet[0], feet[1], feet[2]).Value();
        const gp_Vec start(circle.Location(), feet[0]);
        gp_Dir axis = circle.Axis().Direction();
        if (gp_Vec(circle.Location(), feet[1]).Dot(gp_Vec(axis).Crossed(start)) < 0.0) {
            axis.Reverse();
        }
        ring = gp_Ax2(circle.Location(), axis, start);
        ringRadius = circle.Radius();
        turn = start.AngleWithRef(gp_Vec(circle.Location(), feet[2]), axis);
        turn += turn < 0.0 ? 2.0 * std::numbers::pi : 0.0;
        return true;
    }
};

/// The face of a cylinder, a cone or a torus if the arcs of the balls lie on one. `past` is how far it goes on
/// before the first and after the last of them. `strips` stand on both sides along the lines where it touches them.
TopoDS_Face ExactRounding(const std::vector<Ball>& balls, bool closed, const std::array<double, 2>& past,
                          std::array<TopoDS_Face, 2>& strips) {
    const Ball& first = balls.front();
    const Ball& last = balls.back();
    const double exact = 1.0e-9 * (1.0 + first.center.Distance(last.center) + first.radius);
    const gp_Dir axis = first.ring.Direction();
    const auto alike = [&](const Ball& ball) { return std::abs(ball.turn - first.turn) < 1.0e-9; };
    if (!std::all_of(balls.begin(), balls.end(), alike)) {
        return {};
    }
    const double height = gp_Vec(first.ring.Location(), last.ring.Location()).Dot(axis);
    const double slope = closed || std::abs(height) < exact ? 0.0 : (last.ringRadius - first.ringRadius) / height;
    const auto isAround = [&](const Ball& ball) {
        const gp_Vec offset(first.ring.Location(), ball.ring.Location());
        return offset.Crossed(axis).Magnitude() < exact && ball.ring.Direction().IsEqual(axis, 1.0e-9) &&
               ball.ring.XDirection().IsEqual(first.ring.XDirection(), 1.0e-9) &&
               std::abs(ball.ringRadius - first.ringRadius - slope * offset.Dot(axis)) < exact;
    };
    if (!closed && std::abs(height) > exact && std::all_of(balls.begin(), balls.end(), isAround)) {
        const gp_Ax3 place(first.ring.Location(), axis, first.ring.XDirection());
        const double lean = std::atan(slope);
        const double low = (std::min(0.0, height) - past[height > 0.0 ? 0 : 1]) / std::cos(lean);
        const double high = (std::max(0.0, height) + past[height > 0.0 ? 1 : 0]) / std::cos(lean);
        if (first.ringRadius + std::sin(lean) * std::min(low, high) < kNear) {
            return {};
        }
        for (std::size_t side = 0; side < 2; ++side) {
            const gp_Vec out(first.center, first.feet[2 * side]);
            const gp_Vec along =
                gp_Vec(first.ring.Location(), first.feet[2 * side]).Normalized() * std::sin(lean) + gp_Vec(axis) * std::cos(lean);
            strips[side] =
                BRepBuilderAPI_MakeFace(new Geom_SurfaceOfLinearExtrusion(new Geom_Line(first.feet[2 * side], out), along),
                                        -0.25 * first.radius, 0.25 * first.radius, low, high, kNear);
        }
        if (std::abs(slope) < 1.0e-9) {
            return BRepBuilderAPI_MakeFace(new Geom_CylindricalSurface(place, first.ringRadius), 0.0, first.turn, low, high,
                                           kNear);
        }
        return BRepBuilderAPI_MakeFace(new Geom_ConicalSurface(place, lean, first.ringRadius), 0.0, first.turn, low, high, kNear);
    }
    // A torus: the circles stand around one axis
    const Ball& half = balls[balls.size() / 2];
    if (gp_Vec(first.ring.Location(), half.ring.Location())
            .Crossed(gp_Vec(first.ring.Location(), last.ring.Location()))
            .Magnitude() < exact * exact) {
        return {};
    }
    const gce_MakeCirc through(first.ring.Location(), half.ring.Location(), balls[balls.size() / 4].ring.Location());
    if (!through.IsDone()) {
        return {};
    }
    const gp_Circ path = through.Value();
    const gp_Vec out(path.Location(), first.ring.Location());
    gp_Dir up = path.Axis().Direction();
    if (gp_Vec(up).Crossed(out).Dot(gp_Vec(first.ring.Location(), balls[1].ring.Location())) < 0.0) {
        up.Reverse();
    }
    // Where on the tube the arc starts, and which way it turns
    const gp_Vec tubeStart = first.ring.XDirection();
    const double startAngle = std::atan2(tubeStart.Dot(up), tubeStart.Dot(out.Normalized()));
    const double way =
        gp_Vec(first.ring.YDirection()).Dot(gp_Vec(up) * std::cos(startAngle) - out.Normalized() * std::sin(startAngle)) > 0.0
            ? 1.0
            : -1.0;
    const Handle(Geom_ToroidalSurface) torus =
        new Geom_ToroidalSurface(gp_Ax3(path.Location(), up, out), path.Radius(), first.ringRadius);
    double around = 0.0;
    for (std::size_t i = 0; i < balls.size(); ++i) {
        for (int k = 0; k <= 4; ++k) {
            const double angle = 0.25 * balls[i].turn * k;
            const gp_Pnt at = balls[i].ring.Location().Translated(
                (gp_Vec(balls[i].ring.XDirection()) * std::cos(angle) + gp_Vec(balls[i].ring.YDirection()) * std::sin(angle)) *
                balls[i].ringRadius);
            if (std::abs(balls[i].ringRadius - first.ringRadius) > exact ||
                GeomAPI_ProjectPointOnSurf(at, torus).LowerDistance() > exact) {
                return {};
            }
        }
        if (i > 0) {
            around +=
                gp_Vec(path.Location(), balls[i - 1].ring.Location()).Angle(gp_Vec(path.Location(), balls[i].ring.Location()));
        }
    }
    // An open face starts where its surface does, so that it does not lie over the seam
    const double room = 0.5 * (2.0 * std::numbers::pi - around) - 1.0e-3;
    const double more = closed ? 0.0 : std::min(past[0] / path.Radius(), room);
    const double to = closed ? 2.0 * std::numbers::pi : around + more + std::min(past[1] / path.Radius(), room);
    const gp_Ax1 middle(path.Location(), up);
    torus->Rotate(middle, -more);
    for (std::size_t side = 0; side < 2; ++side) {
        const Handle(Geom_Curve) line = new Geom_Line(first.feet[2 * side], gp_Vec(first.center, first.feet[2 * side]));
        line->Rotate(middle, -more);
        strips[side] = BRepBuilderAPI_MakeFace(new Geom_SurfaceOfRevolution(line, middle), 0.0, to, -0.25 * first.radius,
                                               0.25 * first.radius, kNear);
    }
    return BRepBuilderAPI_MakeFace(torus, 0.0, to, way > 0.0 ? startAngle : startAngle - first.turn,
                                   way > 0.0 ? startAngle + first.turn : startAngle, kNear);
}

} // namespace

} // namespace spark3d::kernel::rounding

namespace spark3d::kernel {

using namespace rounding;

Result<Shape> FullRoundFillet(const Shape& solid, const FullRoundSpec& spec, TopologyHistory* history) {
    const TopoDS_Shape& body = UnwrapShape(solid);
    const ShapeMap all = SubShapes(body, TopAbs_FACE);
    std::array<Wall, 3> walls;
    const std::array<const std::vector<int>*, 3> chosen{&spec.firstSide, &spec.middle, &spec.secondSide};
    ShapeMap used;
    for (std::size_t i = 0; i < 3; ++i) {
        for (const int index : *chosen[i]) {
            if (index < 0 || index >= all.Extent() || used.Contains(all.FindKey(index + 1))) {
                return Out::Failure(kNoSides);
            }
            used.Add(all.FindKey(index + 1));
            walls[i].faces.push_back(TopoDS::Face(all.FindKey(index + 1)));
            walls[i].surfaces.push_back(new ShapeAnalysis_Surface(BRep_Tool::Surface(walls[i].faces.back())));
        }
        if (walls[i].faces.empty()) {
            return Out::Failure(kNoSides);
        }
    }
    return Guarded(kNoRound, [&]() -> Out {
        // The edges where the sides meet the middle
        FacesOfEdges facesOf;
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, facesOf);
        std::array<TopoDS_Wire, 2> rails;
        for (std::size_t side = 0; side < 2; ++side) {
            Handle(NCollection_HSequence<TopoDS_Shape>) edges = new NCollection_HSequence<TopoDS_Shape>;
            for (int i = 1; i <= facesOf.Extent(); ++i) {
                const ShapeList& pair = facesOf.FindFromIndex(i);
                const auto isOf = [&](const Wall& wall, const TopoDS_Shape& face) {
                    return std::any_of(wall.faces.begin(), wall.faces.end(),
                                       [&](const TopoDS_Face& own) { return own.IsSame(face); });
                };
                if (pair.Extent() == 2 && ((isOf(walls[1], pair.First()) && isOf(walls[2 * side], pair.Last())) ||
                                           (isOf(walls[1], pair.Last()) && isOf(walls[2 * side], pair.First())))) {
                    edges->Append(facesOf.FindKey(i));
                }
            }
            const Out rail = ChainOf(edges);
            if (!rail) {
                return Out::Failure("Each side must meet the middle faces along one line of edges");
            }
            rails[side] = TopoDS::Wire(UnwrapShape(rail.value));
        }
        const BRepAdaptor_CompCurve rail(rails[0], true); // By its length, so that it runs evenly from edge to edge
        const double from = rail.FirstParameter();
        const double to = rail.LastParameter();
        const bool closed = rail.Value(from).Distance(rail.Value(to)) < kNear;
        // Past its ends the rail goes on as its curves do, so that the rounding passes through the faces there
        const auto station = [&](double at, gp_Pnt& on, gp_Vec& along) {
            rail.D1(at, on, along);
            along.Normalize();
        };
        // A first ball in the middle of the rail, half as wide as the middle faces there
        gp_Pnt on;
        gp_Vec along;
        station(0.5 * (from + to), on, along);
        const BRepExtrema_DistShapeShape opposite(BRepBuilderAPI_MakeVertex(on).Vertex(), rails[1]);
        gp_Pnt foot;
        gp_Vec outwards;
        gp_Vec outOfMiddle;
        if (!opposite.IsDone() || opposite.NbSolution() < 1 || !walls[0].Touch(on, foot, outwards)) {
            return Out::Failure(kNoRound);
        }
        const gp_Vec width(on, opposite.PointOnShape2(1));
        const double sign = width.Dot(outwards) > 0.0 ? 1.0 : -1.0; // -1 where the rounding takes material away
        if (width.Magnitude() < kNear || !walls[1].Touch(on.Translated(width * 0.5), foot, outOfMiddle) ||
            !walls[2].Touch(opposite.PointOnShape2(1), foot, outwards) || (width.Dot(outwards) < 0.0) != (sign > 0.0)) {
            return Out::Failure(kNoRound);
        }
        // Surfaces that end at their faces go on, for the balls past the ends of the rail. A place on a free
        // surface is found less exactly than on a plane or a cylinder
        double fit = kFit;
        for (Wall& wall : walls) {
            for (Handle(ShapeAnalysis_Surface) & surface : wall.surfaces) {
                fit = surface->Surface()->IsKind(STANDARD_TYPE(Geom_ElementarySurface)) ? fit : 20.0 * kFit;
                Handle(Geom_BoundedSurface) wider = Handle(Geom_BoundedSurface)::DownCast(surface->Surface()->Copy());
                for (int end = 0; end < 4 && !wider.IsNull(); ++end) {
                    if (end < 2 ? !surface->Surface()->IsUPeriodic() : !surface->Surface()->IsVPeriodic()) {
                        GeomLib::ExtendSurfByLength(wider, 2.0 * width.Magnitude(), 2, end < 2, end % 2 == 0);
                    }
                }
                if (!wider.IsNull()) {
                    surface = new ShapeAnalysis_Surface(wider);
                }
            }
        }
        std::map<double, Ball> solved;
        Ball start;
        start.radius = 0.5 * width.Magnitude();
        start.center = on.Translated(width * 0.5 + outOfMiddle * (sign * start.radius));
        const auto ballAt = [&](double at, Ball& ball) {
            if (const auto known = solved.find(at); known != solved.end()) {
                ball = known->second;
                return true;
            }
            // From the nearest ball that is known
            auto next = solved.lower_bound(at);
            if (next == solved.end() || (next != solved.begin() && at - std::prev(next)->first < next->first - at)) {
                next = next == solved.begin() ? next : std::prev(next);
            }
            ball = solved.empty() ? start : next->second;
            gp_Pnt place;
            gp_Vec way;
            station(at, place, way);
            if (!ball.Roll(walls, sign, place, way)) {
                return false;
            }
            solved[at] = ball;
            return true;
        };
        Ball ball;
        constexpr int kSteps = 16;
        std::vector<Ball> balls;
        for (int i = 0; i <= kSteps; ++i) { // From the middle outwards, each from the one before
            const int index = i == 0 ? kSteps / 2 : i <= kSteps / 2 ? kSteps / 2 - i
                                                                    : i;
            if (!ballAt(from + (to - from) * index / kSteps, ball)) {
                return Out::Failure(kNoRound);
            }
        }
        double reach = 0.0;
        for (const auto& known : solved) {
            balls.push_back(known.second);
            reach = std::max(reach, 2.0 * known.second.radius);
        }
        NCollection_Array1<double> joints(1, rail.NbIntervals(GeomAbs_C2) + 1);
        rail.Intervals(joints, GeomAbs_C2);
        // A strip stands on each side where the rounding touches it. The body is cut more reliably along a
        // face that crosses it than along one that only touches it
        std::array<TopoDS_Face, 2> strips;
        TopoDS_Face rounding = ExactRounding(balls, closed, {reach, reach}, strips);
        // No one cylinder, cone or torus along all of the rail: then one for each of its edges, if there is
        ShapeList tools;
        for (int part = joints.Lower(); rounding.IsNull() && joints.Length() > 2 && part < joints.Upper(); ++part) {
            std::vector<Ball> some;
            for (int i = 0; i <= kSteps; ++i) {
                if (!ballAt(joints(part) + (joints(part + 1) - joints(part)) * i / kSteps, ball)) {
                    return Out::Failure(kNoRound);
                }
                some.push_back(ball);
            }
            const double before = closed || part > joints.Lower() ? 0.0 : reach;
            const double after = closed || part + 1 < joints.Upper() ? 0.0 : reach;
            const TopoDS_Face piece = ExactRounding(some, false, {before, after}, strips);
            if (piece.IsNull()) {
                tools.Clear();
                break;
            }
            tools.Append(piece);
            tools.Append(strips[0]);
            tools.Append(strips[1]);
        }
        if (rounding.IsNull() && tools.IsEmpty()) {
            const auto swept = Swept(
                [&](double at, Section& poles) {
                    Ball here;
                    if (!ballAt(at, here)) {
                        return false;
                    }
                    poles = here.Poles();
                    for (const std::size_t side : {std::size_t{0}, std::size_t{2}}) {
                        const gp_XYZ touch = here.feet[side].XYZ();
                        const gp_XYZ out = (touch - here.center.XYZ()) * 0.25;
                        poles.insert(poles.end(), {{touch - out, 1.0}, {touch, 1.0}, {touch + out, 1.0}});
                    }
                    return true;
                },
                closed ? from : from - reach, closed ? to : to + reach, closed,
                {{5, 2, {0.0, 0.5, 1.0}}, {3, 1, {0.0, 0.5, 1.0}}, {3, 1, {0.0, 0.5, 1.0}}}, fit, {joints.begin(), joints.end()});
            if (swept.empty()) {
                return Out::Failure(kNoRound);
            }
            rounding = BRepBuilderAPI_MakeFace(swept[0], kNear);
            strips = {BRepBuilderAPI_MakeFace(swept[1], kNear).Face(), BRepBuilderAPI_MakeFace(swept[2], kNear).Face()};
        }
        // The faces of the body and the rounding divide space into cells. The cells just outside the arcs lie
        // between the rounding and the middle faces: they go away from the body, or come to it
        const TopoDS_Shape copy = CopyOf(body);
        ShapeList parts;
        parts.Append(copy);
        if (tools.IsEmpty()) {
            tools.Append(rounding);
            tools.Append(strips[0]);
            tools.Append(strips[1]);
        }
        parts.Append(tools);
        TopoDS_Shape pieces;
        TopologyHistory cutting;
        const auto join = [&]() {
            BOPAlgo_MakerVolume maker;
            maker.SetArguments(parts);
            maker.SetIntersect(true);
            maker.SetAvoidInternalShapes(true);
            maker.SetRunParallel(false);
            const Handle(detail::TimeLimit) limit = new detail::TimeLimit(std::chrono::seconds(20));
            maker.Perform(limit->Range());
            const ShapeMap cells = SubShapes(maker.HasErrors() ? TopoDS_Shape() : maker.Shape(), TopAbs_SOLID);
            ShapeMap once;
            ShapeMap twice; // Faces between two cells of the new body
            bool isFound = false;
            for (int i = 1; i <= cells.Extent(); ++i) {
                const bool isBetween = std::any_of(balls.begin(), balls.end(), [&](const Ball& here) {
                    for (const double share : {0.25, 0.75}) {
                        const gp_Vec out = gp_Vec(here.ring.XDirection()) * std::cos(share * here.turn) +
                                           gp_Vec(here.ring.YDirection()) * std::sin(share * here.turn);
                        const gp_Pnt probe = here.ring.Location().Translated(out * (here.ringRadius + 1.0e-3 * here.radius));
                        if (BRepClass3d_SolidClassifier(cells.FindKey(i), probe, 1.0e-7).State() == TopAbs_IN) {
                            return true;
                        }
                    }
                    return false;
                });
                isFound = isFound || isBetween;
                if (isBetween ? sign < 0.0 : !LiesIn(body, cells.FindKey(i), 1.0e-3 * reach)) {
                    continue;
                }
                for (TopExp_Explorer face(cells.FindKey(i), TopAbs_FACE); face.More(); face.Next()) {
                    if (once.Contains(face.Current())) {
                        twice.Add(face.Current());
                    }
                    once.Add(face.Current());
                }
            }
            ShapeList faces;
            for (int i = 1; i <= once.Extent(); ++i) {
                if (!twice.Contains(once.FindKey(i))) {
                    faces.Append(once.FindKey(i));
                }
            }
            BOPAlgo_BuilderSolid joiner;
            joiner.SetShapes(faces);
            joiner.Perform();
            if (!isFound || joiner.HasErrors() || joiner.Areas().Extent() != 1) {
                return false;
            }
            pieces = joiner.Areas().First();
            cutting = Followed(copy, pieces, [&](const TopoDS_Shape& shape) { return NowOf(*maker.History(), shape); });
            return true;
        };
        bool isJoined = join();

        if (!isJoined && sign > 0.0) {
            // A groove that is open at its ends: the faces there, made wider, close the space under the rounding
            Bnd_Box around;
            for (const TopoDS_Face& face : walls[1].faces) {
                BRepBndLib::AddOptimal(face, around, false);
            }
            around.Enlarge(reach);
            for (int i = 1; i <= facesOf.Extent(); ++i) {
                const ShapeList& pair = facesOf.FindFromIndex(i);
                for (const TopoDS_Shape& face : pair) {
                    const TopoDS_Shape& other = face.IsSame(pair.First()) ? pair.Last() : pair.First();
                    const auto isMiddle = [&](const TopoDS_Face& middle) { return middle.IsSame(other); };
                    if (used.Contains(face) || std::none_of(walls[1].faces.begin(), walls[1].faces.end(), isMiddle)) {
                        continue;
                    }
                    const Handle(ShapeAnalysis_Surface) wider = new ShapeAnalysis_Surface(BRep_Tool::Surface(TopoDS::Face(face)));
                    Bnd_Box2d place;
                    for (int corner = 0; corner < 8; ++corner) {
                        const gp_Pnt low = around.CornerMin();
                        const gp_Pnt high = around.CornerMax();
                        place.Add(wider->ValueOfUV(gp_Pnt((corner & 1) != 0 ? high.X() : low.X(),
                                                          (corner & 2) != 0 ? high.Y() : low.Y(),
                                                          (corner & 4) != 0 ? high.Z() : low.Z()),
                                                   kNear));
                    }
                    double u0 = 0.0;
                    double v0 = 0.0;
                    double u1 = 0.0;
                    double v1 = 0.0;
                    place.Get(u0, v0, u1, v1);
                    parts.Append(BRepBuilderAPI_MakeFace(wider->Surface(), u0, u1, v0, v1, kNear).Face());
                }
            }
            isJoined = join();
        }
        if (!isJoined) {
            return Out::Failure(kNoRound);
        }
        // The rounding comes in two pieces where it touches the middle faces, and the faces at the ends of a
        // groove get pieces more. They become one face each; faces that were two before stay two
        const ShapeMap facesNow = SubShapes(pieces, TopAbs_FACE);
        std::vector<int> origin(static_cast<std::size_t>(facesNow.Extent()), -1);
        for (std::size_t i = 0; i < cutting.faces.size(); ++i) {
            for (const int image : cutting.faces[i]) {
                origin[static_cast<std::size_t>(image)] = static_cast<int>(i);
            }
        }
        FacesOfEdges besides;
        TopExp::MapShapesAndAncestors(pieces, TopAbs_EDGE, TopAbs_FACE, besides);
        NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> kept;
        for (int i = 1; i <= besides.Extent(); ++i) {
            const ShapeList& pair = besides.FindFromIndex(i);
            const int one = origin[static_cast<std::size_t>(facesNow.FindIndex(pair.First()) - 1)];
            const int two = origin[static_cast<std::size_t>(facesNow.FindIndex(pair.Last()) - 1)];
            const TopoDS_Edge edge = TopoDS::Edge(besides.FindKey(i));
            if (one < 0 || two < 0 || one == two) {
                continue;
            }
            std::array<gp_Vec, 2> normals;
            for (std::size_t side = 0; side < 2; ++side) {
                const TopoDS_Face face = TopoDS::Face(side == 0 ? pair.First() : pair.Last());
                double low = 0.0;
                double high = 0.0;
                const gp_Pnt2d uv = BRep_Tool::CurveOnSurface(edge, face, low, high)->Value(0.5 * (low + high));
                gp_Pnt at;
                gp_Vec alongU;
                gp_Vec alongV;
                BRep_Tool::Surface(face)->D1(uv.X(), uv.Y(), at, alongU, alongV);
                normals[side] = alongU.Crossed(alongV);
            }
            if (normals[0].CrossMagnitude(normals[1]) < 1.0e-6 * normals[0].Magnitude() * normals[1].Magnitude()) {
                kept.Add(edge);
            }
        }
        ShapeUpgrade_UnifySameDomain unify(pieces, true, true, false);
        unify.KeepShapes(kept);
        unify.Build();
        const TopoDS_Shape made = unify.Shape();
        const TopologyHistory merging =
            Followed(pieces, made, [&](const TopoDS_Shape& shape) { return NowOf(*unify.History(), shape); });
        // What goes away or comes lies between the rounding and the middle faces. A face that is much smaller
        // than those and was not there before is a splinter that a failed cut left
        const auto areaOf = [](const TopoDS_Shape& face) {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(face, props);
            return props.Mass();
        };
        double middleArea = 0.0;
        for (const TopoDS_Face& face : walls[1].faces) {
            middleArea += areaOf(face);
        }
        const ShapeMap before = SubShapes(copy, TopAbs_FACE);
        const ShapeMap after = SubShapes(made, TopAbs_FACE);
        for (int i = 1; i <= after.Extent(); ++i) {
            if (!before.Contains(after.FindKey(i)) && areaOf(after.FindKey(i)) < 1.0e-4 * middleArea) {
                return Out::Failure(kNoRound);
            }
        }
        const double moved = sign * (VolumeOf(made) - VolumeOf(body));
        if (!(moved > 0.0) || moved > reach * middleArea || SubShapes(made, TopAbs_SOLID).Extent() != 1) {
            return Out::Failure(kNoRound);
        }
        const TopologyHistory steps = JoinHistories(cutting, merging);
        for (const int index : spec.middle) {
            if (!steps.faces[static_cast<std::size_t>(index)].empty()) {
                return Out::Failure(kNoSides); // A middle face that is still there does not lie between the sides
            }
        }
        if (history != nullptr) {
            *history = steps;
        }
        return Checked(made, kNoRound);
    });
}

} // namespace spark3d::kernel
