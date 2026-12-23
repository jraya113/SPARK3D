#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/smooth_fillets.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Surface.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::kernel;
constexpr double kPi = std::numbers::pi;
using FaceMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

double Volume(const Shape& shape) { return KernelAdapter::ComputeVolume(shape).value; }

bool IsSound(const Shape& shape) {
    return KernelAdapter::Validate(shape).isValid && BRepCheck_Analyzer(OcctShape(shape)).IsValid();
}

std::vector<int> Faces(const Shape& shape, const std::function<bool(const FaceInfo&)>& isMeant) {
    std::vector<int> found;
    for (const FaceInfo& face : KernelAdapter::EnumerateFaces(shape)) {
        if (isMeant(face)) {
            found.push_back(face.index);
        }
    }
    return found;
}

std::vector<int> Edges(const Shape& shape, const std::function<bool(const EdgeInfo&)>& isMeant) {
    std::vector<int> found;
    const auto edges = KernelAdapter::EnumerateEdges(shape);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (isMeant(edges[i])) {
            found.push_back(static_cast<int>(i));
        }
    }
    return found;
}

int Count(const Shape& shape, FaceSurfaceType type) {
    return static_cast<int>(Faces(shape, [&](const FaceInfo& face) { return face.surfaceType == type; }).size());
}

/// A face at a place on one of its edges: the point, the normal and the curvature of the face square to the edge.
struct Across {
    gp_Pnt at;
    gp_Vec normal;
    double bend = 0.0;
};

Across AcrossEdge(const TopoDS_Edge& edge, const TopoDS_Face& face, double parameter, const gp_Vec& along) {
    double from = 0.0;
    double to = 0.0;
    const gp_Pnt2d uv = BRep_Tool::CurveOnSurface(edge, face, from, to)->Value(parameter);
    gp_Vec du;
    gp_Vec dv;
    gp_Vec duu;
    gp_Vec dvv;
    gp_Vec duv;
    Across found;
    BRep_Tool::Surface(face)->D2(uv.X(), uv.Y(), found.at, du, dv, duu, dvv, duv);
    found.normal = du.Crossed(dv).Normalized();
    const gp_Vec way = found.normal.Crossed(along).Normalized();
    const double uu = du.Dot(du);
    const double mixed = du.Dot(dv);
    const double vv = dv.Dot(dv);
    const double a = (way.Dot(du) * vv - way.Dot(dv) * mixed) / (uu * vv - mixed * mixed);
    const double b = (way.Dot(dv) * uu - way.Dot(du) * mixed) / (uu * vv - mixed * mixed);
    found.bend = (duu * (a * a) + duv * (2.0 * a * b) + dvv * (b * b)).Dot(found.normal);
    return found;
}

/// How the faces of one kind go on into their neighbours of other kinds, measured at 17 places of every edge
/// between them.
struct Joints {
    int smooth = 0;             // Edges where both faces have one tangent plane
    double gap = 0.0;           // Between the two faces and the edge, at all edges
    double angle = 0.0;         // Between the normals, at the smooth edges
    double bend = 0.0;          // Difference of the curvature square to a smooth edge
    std::vector<gp_Pnt> places; // Three on each smooth edge
};

Joints JointsOf(const Shape& body, FaceSurfaceType kind) {
    const TopoDS_Shape& shape = OcctShape(body);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> beside;
    FaceMap all;
    TopExp::MapShapes(shape, TopAbs_FACE, all);
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, beside);
    const auto info = KernelAdapter::EnumerateFaces(body);
    const auto isOfKind = [&](const TopoDS_Shape& face) {
        return info[static_cast<std::size_t>(all.FindIndex(face) - 1)].surfaceType == kind;
    };
    Joints joints;
    for (int i = 1; i <= beside.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(beside.FindKey(i));
        const auto& pair = beside.FindFromIndex(i);
        if (pair.Extent() != 2 || pair.First().IsSame(pair.Last()) || BRep_Tool::Degenerated(edge) ||
            isOfKind(pair.First()) == isOfKind(pair.Last())) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        Joints here;
        bool isSmooth = true;
        for (int k = 0; k < 17; ++k) {
            const double t = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * (k + 0.5) / 17.0;
            gp_Pnt at;
            gp_Vec along;
            curve.D1(t, at, along);
            const Across one = AcrossEdge(edge, TopoDS::Face(pair.First()), t, along);
            const Across two = AcrossEdge(edge, TopoDS::Face(pair.Last()), t, along);
            const double sign = one.normal.Dot(two.normal) < 0.0 ? -1.0 : 1.0;
            const double angle = one.normal.Angle(two.normal * sign);
            isSmooth = isSmooth && angle < 1.0e-2;
            here.gap = std::max({here.gap, one.at.Distance(two.at), one.at.Distance(at)});
            here.angle = std::max(here.angle, angle);
            here.bend = std::max(here.bend, std::abs(one.bend - sign * two.bend));
            if (k % 6 == 2) {
                here.places.push_back(at);
            }
        }
        joints.gap = std::max(joints.gap, here.gap);
        if (isSmooth) {
            ++joints.smooth;
            joints.angle = std::max(joints.angle, here.angle);
            joints.bend = std::max(joints.bend, here.bend);
            joints.places.insert(joints.places.end(), here.places.begin(), here.places.end());
        }
    }
    return joints;
}

/// The smooth fillet of a test, checked against the round fillet at the same edges: it is sound, meets the
/// faces beside it along the same lines, and goes on from them without a step in direction or curvature.
Shape Smoothed(const Shape& body, const std::vector<int>& edges, double radius, int contactLines, double exactness = 1.0e-7) {
    const auto smooth = SmoothFilletEdges(body, edges, radius);
    EXPECT_TRUE(smooth.ok) << smooth.error;
    const auto round = KernelAdapter::FilletEdges(body, edges, radius);
    EXPECT_TRUE(round.ok) << round.error;
    if (!smooth.ok || !round.ok) {
        return {};
    }
    EXPECT_TRUE(IsSound(smooth.value));
    const Joints joints = JointsOf(smooth.value, FaceSurfaceType::BSpline);
    EXPECT_EQ(joints.smooth, contactLines);
    EXPECT_LT(joints.gap, 1.0e-5);
    EXPECT_LT(joints.angle, 100.0 * exactness);
    EXPECT_LT(joints.bend, 100.0 * exactness);
    // The lines of contact are edges of the round fillet too
    BRep_Builder builder;
    TopoDS_Compound lines;
    builder.MakeCompound(lines);
    for (TopExp_Explorer edge(OcctShape(round.value), TopAbs_EDGE); edge.More(); edge.Next()) {
        builder.Add(lines, edge.Current());
    }
    for (const gp_Pnt& place : joints.places) {
        const BRepExtrema_DistShapeShape off(BRepBuilderAPI_MakeVertex(place).Vertex(), lines);
        EXPECT_TRUE(off.IsDone() && off.Value() < 1.0e-5) << place.X() << " " << place.Y() << " " << place.Z();
    }
    return smooth.value;
}

Shape Box() { return KernelAdapter::MakeBox(10.0, 20.0, 30.0, {0.0, 0.0, 0.0}).value; }

bool IsUpright(const EdgeInfo& edge) {
    return std::abs(edge.start.x - edge.end.x) < 1.0e-9 && std::abs(edge.start.y - edge.end.y) < 1.0e-9;
}

FullRoundSpec Between(const Shape& body, const std::function<bool(const FaceInfo&)>& first,
                      const std::function<bool(const FaceInfo&)>& middle, const std::function<bool(const FaceInfo&)>& second) {
    FullRoundSpec spec;
    spec.firstSide = Faces(body, first);
    spec.middle = Faces(body, middle);
    spec.secondSide = Faces(body, second);
    return spec;
}

/// The full round of a test: sound, with roundings of this kind only, that go on smoothly into the sides
/// along `contactLines` edges and touch the faces they replace.
Shape FullRound(const Shape& body, const FullRoundSpec& spec, FaceSurfaceType kind, int contactLines, double exactness = 1.0e-9) {
    const auto made = FullRoundFillet(body, spec);
    EXPECT_TRUE(made.ok) << made.error;
    if (!made.ok) {
        return {};
    }
    EXPECT_TRUE(IsSound(made.value));
    const Joints joints = JointsOf(made.value, kind);
    EXPECT_EQ(joints.smooth, contactLines);
    EXPECT_LT(joints.gap, 1.0e-5);
    EXPECT_LT(joints.angle, exactness);
    FaceMap before;
    TopExp::MapShapes(OcctShape(body), TopAbs_FACE, before);
    FaceMap after;
    TopExp::MapShapes(OcctShape(made.value), TopAbs_FACE, after);
    for (const int middle : spec.middle) {
        double distance = 1.0;
        for (const int rounding : Faces(made.value, [&](const FaceInfo& face) { return face.surfaceType == kind; })) {
            const BRepExtrema_DistShapeShape between(after(rounding + 1), before(middle + 1));
            distance = std::min(distance, between.IsDone() ? between.Value() : 1.0);
        }
        EXPECT_LT(distance, 1.0e-5) << "middle face " << middle;
    }
    return made.value;
}

bool IsAt(double value, double place) { return std::abs(value - place) < 1.0e-6; }

/// A plate along x that is 6 thick and 20 high.
Shape Plate() { return KernelAdapter::MakeBox(40.0, 6.0, 20.0, {0.0, 0.0, 0.0}).value; }

FullRoundSpec PlateTop(const Shape& plate) {
    return Between(
        plate, [](const FaceInfo& f) { return f.normal.y < -0.9; }, [](const FaceInfo& f) { return f.normal.z > 0.5; },
        [](const FaceInfo& f) { return f.normal.y > 0.9; });
}

/// The part of a round fillet of this radius that a corner of 90 degrees loses, per length.
double CornerArea(double radius) { return (1.0 - kPi / 4.0) * radius * radius; }

/// A tube around z with its faces: the outer side first, the top in the middle, the bore second.
Shape Tube(double boreOffset, FullRoundSpec& spec) {
    const Shape outer = KernelAdapter::MakeCylinder(20.0, 30.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const Shape bore = KernelAdapter::MakeCylinder(14.0, 40.0, {{boreOffset, 0.0, -5.0}, {0.0, 0.0, 1.0}}).value;
    const Shape tube = KernelAdapter::Boolean(outer, bore, BooleanOp::Cut).value;
    spec = Between(
        tube, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder && f.area > 3000.0; },
        [](const FaceInfo& f) { return f.centroid.z > 29.0; },
        [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder && f.area < 3000.0; });
    return tube;
}

// ---- Smooth fillet ----

TEST(SmoothFillet, RoundFilletsOfOcctHaveAStepInCurvatureWhateverTheirSettings) {
    for (const ChFi3d_FilletShape shape : {ChFi3d_Rational, ChFi3d_QuasiAngular, ChFi3d_Polynomial}) {
        for (const GeomAbs_Shape continuity : {GeomAbs_C1, GeomAbs_C2}) {
            const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape();
            NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
            TopExp::MapShapes(box, TopAbs_EDGE, edges);
            BRepFilletAPI_MakeFillet fillet(box, shape);
            fillet.SetContinuity(continuity, 1.0e-4);
            fillet.Add(2.0, TopoDS::Edge(edges(1)));
            fillet.Build();
            ASSERT_TRUE(fillet.IsDone());
            const Joints joints = JointsOf(FromOcctShape(fillet.Shape()), FaceSurfaceType::Cylinder);
            EXPECT_EQ(joints.smooth, 2);
            EXPECT_NEAR(joints.bend, 0.5, 1.0e-9); // 1 / radius
        }
    }
}

TEST(SmoothFillet, StraightEdgeGoesOnFromBothFacesWithoutCurvature) {
    const Shape box = Box();
    TopologyHistory history;
    const auto smooth = SmoothFilletEdges(box, {0}, 2.0, &history);
    ASSERT_TRUE(smooth.ok) << smooth.error;
    const Shape checked = Smoothed(box, {0}, 2.0, 2, 1.0e-12);
    EXPECT_EQ(Count(checked, FaceSurfaceType::BSpline), 1);

    // Less goes away than with a round fillet, which takes (1 - pi/4) r^2 per length
    const double round = 6000.0 - CornerArea(2.0) * 30.0;
    EXPECT_NEAR(Volume(KernelAdapter::FilletEdges(box, {0}, 2.0).value), round, 1.0e-6);
    EXPECT_GT(Volume(smooth.value), round + 1.0);
    EXPECT_LT(Volume(smooth.value), 6000.0 - 0.5 * CornerArea(2.0) * 30.0);

    // Every face is still there as one face, the edge is gone, the other edges are one edge each
    const auto before = KernelAdapter::EnumerateFaces(box);
    const auto after = KernelAdapter::EnumerateFaces(smooth.value);
    ASSERT_EQ(history.faces.size(), before.size());
    ASSERT_EQ(history.edges.size(), 12U);
    std::vector<bool> isOld(after.size(), false);
    for (std::size_t i = 0; i < before.size(); ++i) {
        ASSERT_EQ(history.faces[i].size(), 1U) << "face " << i;
        const FaceInfo& now = after.at(static_cast<std::size_t>(history.faces[i].front()));
        EXPECT_EQ(now.surfaceType, FaceSurfaceType::Plane);
        EXPECT_NEAR(now.normal.x * before[i].normal.x + now.normal.y * before[i].normal.y + now.normal.z * before[i].normal.z,
                    1.0, 1.0e-9);
        isOld[static_cast<std::size_t>(now.index)] = true;
    }
    for (const FaceInfo& face : after) {
        EXPECT_EQ(isOld[static_cast<std::size_t>(face.index)], face.surfaceType != FaceSurfaceType::BSpline);
    }
    for (std::size_t i = 0; i < history.edges.size(); ++i) {
        EXPECT_EQ(history.edges[i].size(), i == 0 ? 0U : 1U) << "edge " << i;
    }
}

TEST(SmoothFillet, WorksOnABodyThatWasMovedAndTurned) {
    const auto moved = RotateShape(TranslateShape(Box(), {5.0, 6.0, 7.0}).value, {{1.0, 2.0, 3.0}, {0.3, 0.5, 0.8}}, 33.0);
    ASSERT_TRUE(moved.ok);
    const Shape smooth = Smoothed(moved.value, Edges(Box(), IsUpright), 2.0, 8);
    EXPECT_NEAR(Volume(smooth), Volume(Smoothed(Box(), Edges(Box(), IsUpright), 2.0, 8)), 1.0e-6);
}

TEST(SmoothFillet, RimsOfACylinderAreClosedLoops) {
    const Shape cylinder = KernelAdapter::MakeCylinder(10.0, 20.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const auto isRim = [](const EdgeInfo& edge) { return edge.curveType == EdgeCurveType::Circle; };
    const Shape smooth = Smoothed(cylinder, Edges(cylinder, isRim), 2.0, 4);
    EXPECT_EQ(Count(smooth, FaceSurfaceType::BSpline), 2);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(smooth).size(), 5U);
}

TEST(SmoothFillet, ChainOfTangentEdgesAroundAPlateWithRoundCorners) {
    const Shape box = KernelAdapter::MakeBox(40.0, 30.0, 10.0, {0.0, 0.0, 0.0}).value;
    const Shape plate = KernelAdapter::FilletEdges(box, Edges(box, IsUpright), 5.0).value;
    const auto isOnTop = [](const EdgeInfo& edge) { return edge.start.z > 9.9 && edge.end.z > 9.9; };
    const Shape smooth = Smoothed(plate, Edges(plate, isOnTop), 2.0, 16);
    EXPECT_EQ(Count(smooth, FaceSurfaceType::BSpline), 8);
}

TEST(SmoothFillet, EdgesThatMeetTwoByTwoGetMitres) {
    const Shape box = KernelAdapter::MakeBox(40.0, 30.0, 10.0, {0.0, 0.0, 0.0}).value;
    const auto isOnTop = [](const EdgeInfo& edge) { return edge.start.z > 9.9 && edge.end.z > 9.9; };
    const Shape smooth = Smoothed(box, Edges(box, isOnTop), 2.0, 8);
    EXPECT_EQ(Count(smooth, FaceSurfaceType::BSpline), 4);
}

TEST(SmoothFillet, InnerAndOuterEdgeOfAnAngle) {
    const Shape angle = KernelAdapter::Boolean(KernelAdapter::MakeBox(30.0, 20.0, 10.0, {0.0, 0.0, 0.0}).value,
                                               KernelAdapter::MakeBox(10.0, 20.0, 20.0, {0.0, 0.0, 0.0}).value, BooleanOp::Fuse)
                            .value;
    const auto isInner = [](const EdgeInfo& edge) { return IsAt(edge.midpoint.x, 10.0) && IsAt(edge.midpoint.z, 10.0); };
    const auto isOuter = [](const EdgeInfo& edge) { return IsAt(edge.midpoint.x, 10.0) && IsAt(edge.midpoint.z, 20.0); };
    const Shape inner = Smoothed(angle, Edges(angle, isInner), 3.0, 2);
    // An inner edge gains material, and less than with a round fillet
    EXPECT_GT(Volume(inner), Volume(angle) + 0.5 * CornerArea(3.0) * 20.0);
    EXPECT_LT(Volume(inner), Volume(angle) + CornerArea(3.0) * 20.0 - 1.0);
    const auto isEither = [&](const EdgeInfo& edge) { return isInner(edge) || isOuter(edge); };
    const Shape both = Smoothed(angle, Edges(angle, isEither), 3.0, 4);
    EXPECT_NEAR(Volume(both), Volume(angle), 1.0e-6); // What the inner edge gains, the outer one loses
}

TEST(SmoothFillet, TakesOverTheCurvatureOfACylinderBesideIt) {
    const Shape cylinder = KernelAdapter::MakeCylinder(10.0, 30.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const Shape flat =
        KernelAdapter::Boolean(cylinder, KernelAdapter::MakeBox(30.0, 30.0, 40.0, {6.0, -15.0, -5.0}).value, BooleanOp::Cut)
            .value;
    const auto isBesideFlat = [](const EdgeInfo& edge) {
        return edge.curveType == EdgeCurveType::Line && std::abs(edge.start.z - edge.end.z) > 1.0 && IsAt(edge.midpoint.x, 6.0);
    };
    const Shape smooth = Smoothed(flat, Edges(flat, isBesideFlat), 2.0, 4);

    // At the cylinder the fillet is curved like it, 1/10, and at the flat it is flat
    const TopoDS_Shape& shape = OcctShape(smooth);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> beside;
    FaceMap all;
    TopExp::MapShapes(shape, TopAbs_FACE, all);
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, beside);
    const auto faces = KernelAdapter::EnumerateFaces(smooth);
    int found = 0;
    for (int i = 1; i <= beside.Extent(); ++i) {
        const auto& pair = beside.FindFromIndex(i);
        const FaceSurfaceType one = faces[static_cast<std::size_t>(all.FindIndex(pair.First()) - 1)].surfaceType;
        const FaceSurfaceType two = faces[static_cast<std::size_t>(all.FindIndex(pair.Last()) - 1)].surfaceType;
        if ((one == FaceSurfaceType::BSpline) == (two == FaceSurfaceType::BSpline) ||
            (one != FaceSurfaceType::Cylinder && two != FaceSurfaceType::Cylinder)) {
            continue;
        }
        const TopoDS_Edge edge = TopoDS::Edge(beside.FindKey(i));
        const BRepAdaptor_Curve curve(edge);
        const double middle = 0.5 * (curve.FirstParameter() + curve.LastParameter());
        gp_Pnt at;
        gp_Vec along;
        curve.D1(middle, at, along);
        const TopoDS_Face fillet = TopoDS::Face(one == FaceSurfaceType::BSpline ? pair.First() : pair.Last());
        EXPECT_NEAR(std::abs(AcrossEdge(edge, fillet, middle, along).bend), 0.1, 1.0e-9);
        ++found;
    }
    EXPECT_EQ(found, 2);
}

TEST(SmoothFillet, RimOfAHoleAndEndOnASlantedFace) {
    const Shape plate = KernelAdapter::MakeBox(30.0, 20.0, 10.0, {0.0, 0.0, 0.0}).value;
    const Shape drilled =
        KernelAdapter::Boolean(plate, KernelAdapter::MakeCylinder(4.0, 40.0, {{15.0, 10.0, -5.0}, {0.0, 0.0, 1.0}}).value,
                               BooleanOp::Cut)
            .value;
    const auto isUpperRim = [](const EdgeInfo& edge) { return edge.curveType == EdgeCurveType::Circle && edge.midpoint.z > 9.0; };
    Smoothed(drilled, Edges(drilled, isUpperRim), 1.5, 2);

    // A bar whose end is cut at a slant: the end face is trimmed anew to the fillet
    const Shape bar =
        KernelAdapter::Extrude(KernelAdapter::MakePolygonFace({{0.0, 0.0}, {30.0, 0.0}, {20.0, 10.0}, {0.0, 10.0}}).value,
                               {0.0, 0.0, 1.0}, 20.0)
            .value;
    const auto isLong = [](const EdgeInfo& edge) { return IsAt(edge.midpoint.y, 0.0) && IsAt(edge.midpoint.z, 20.0); };
    ASSERT_EQ(Edges(bar, isLong).size(), 1U);
    Smoothed(bar, Edges(bar, isLong), 2.0, 2);
}

TEST(SmoothFillet, EdgesOfBallsAndOfCrossingCylinders) {
    const Shape ball = KernelAdapter::MakeSphere(10.0, {0.0, 0.0, 0.0}).value;
    const Shape cap =
        KernelAdapter::Boolean(ball, KernelAdapter::MakeBox(30.0, 30.0, 30.0, {-15.0, -15.0, 5.0}).value, BooleanOp::Cut).value;
    const auto isCut = [](const EdgeInfo& edge) { return edge.curveType == EdgeCurveType::Circle && IsAt(edge.midpoint.z, 5.0); };
    Smoothed(cap, Edges(cap, isCut), 1.5, 2, 1.0e-6);

    // The edges where two cylinders cross are no lines or circles; there the round fillet of OCCT, whose
    // lines of contact the smooth one keeps, is itself only this exact
    const Shape upright = KernelAdapter::MakeCylinder(10.0, 20.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const Shape lying = KernelAdapter::MakeCylinder(6.0, 40.0, {{0.0, -20.0, 10.0}, {0.0, 1.0, 0.0}}).value;
    const Shape cross = KernelAdapter::Boolean(upright, lying, BooleanOp::Fuse).value;
    const auto isCrossing = [](const EdgeInfo& edge) {
        return edge.curveType != EdgeCurveType::Circle && edge.curveType != EdgeCurveType::Line;
    };
    const std::vector<int> crossings = Edges(cross, isCrossing);
    ASSERT_FALSE(crossings.empty());
    const auto smooth = SmoothFilletEdges(cross, crossings, 1.5);
    ASSERT_TRUE(smooth.ok) << smooth.error;
    EXPECT_TRUE(IsSound(smooth.value));
    const Joints joints = JointsOf(smooth.value, FaceSurfaceType::BSpline);
    const Joints round = JointsOf(KernelAdapter::FilletEdges(cross, crossings, 1.5).value, FaceSurfaceType::BSpline);
    EXPECT_GT(joints.smooth, 0);
    EXPECT_LT(joints.gap, 2.0e-5);
    EXPECT_LT(joints.angle, std::max(2.0 * round.angle, 1.0e-4));
    EXPECT_LT(joints.bend, 1.0e-4);
    EXPECT_GT(Volume(smooth.value), Volume(cross));
}

TEST(SmoothFillet, ResultTakesCutsAndFilletsAfterwards) {
    const Shape box = KernelAdapter::MakeBox(40.0, 30.0, 10.0, {0.0, 0.0, 0.0}).value;
    const auto isOnTop = [](const EdgeInfo& edge) { return edge.start.z > 9.9 && edge.end.z > 9.9; };
    const Shape smooth = Smoothed(box, Edges(box, isOnTop), 2.0, 8);

    // A notch through the fillet: the same notch takes less from the box that is not rounded
    const Shape notch = KernelAdapter::MakeBox(10.0, 10.0, 20.0, {15.0, -5.0, -5.0}).value;
    const auto cut = KernelAdapter::Boolean(smooth, notch, BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_TRUE(IsSound(cut.value));
    EXPECT_GT(Volume(cut.value), Volume(smooth) - 500.0);
    EXPECT_LT(Volume(cut.value), Volume(smooth) - 500.0 + CornerArea(2.0) * 10.0);

    const auto round = KernelAdapter::FilletEdges(smooth, Edges(smooth, IsUpright), 1.0);
    ASSERT_TRUE(round.ok) << round.error;
    EXPECT_TRUE(IsSound(round.value));
    EXPECT_LT(Volume(round.value), Volume(smooth));

    const auto isBelow = [](const EdgeInfo& edge) { return edge.start.z < 0.1 && edge.end.z < 0.1; };
    const auto again = SmoothFilletEdges(smooth, Edges(smooth, isBelow), 2.0);
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_TRUE(IsSound(again.value));
    EXPECT_NEAR(Volume(box) - Volume(again.value), 2.0 * (Volume(box) - Volume(smooth)), 1.0e-5);
}

TEST(SmoothFillet, RefusesWhatItCannotRound) {
    const Shape box = Box();
    const auto isAtCorner = [](const EdgeInfo& edge) {
        return std::abs(edge.start.x) + std::abs(edge.start.y) + std::abs(edge.start.z) < 1.0e-9 ||
               std::abs(edge.end.x) + std::abs(edge.end.y) + std::abs(edge.end.z) < 1.0e-9;
    };
    ASSERT_EQ(Edges(box, isAtCorner).size(), 3U);
    const auto corner = SmoothFilletEdges(box, Edges(box, isAtCorner), 2.0);
    EXPECT_FALSE(corner.ok);
    EXPECT_NE(corner.error.find("three of its edges meet"), std::string::npos) << corner.error;

    EXPECT_FALSE(SmoothFilletEdges(box, {0}, 0.0).ok);
    EXPECT_FALSE(SmoothFilletEdges(box, {0}, -1.0).ok);
    EXPECT_FALSE(SmoothFilletEdges(box, {0}, 12.0).ok); // Wider than the box
    EXPECT_FALSE(SmoothFilletEdges(box, {}, 2.0).ok);
    EXPECT_FALSE(SmoothFilletEdges(box, {99}, 2.0).ok);
    EXPECT_FALSE(SmoothFilletEdges(Shape{}, {0}, 2.0).ok);
    EXPECT_FALSE(SmoothFilletEdges(KernelAdapter::MakeRectangleFace(10.0, 10.0).value, {0}, 2.0).ok);
}

// ---- Full round fillet ----

TEST(FullRound, ParallelSidesGetAnExactHalfCylinder) {
    const Shape plate = Plate();
    const FullRoundSpec spec = PlateTop(plate);
    TopologyHistory history;
    const auto made = FullRoundFillet(plate, spec, &history);
    ASSERT_TRUE(made.ok) << made.error;
    const Shape round = FullRound(plate, spec, FaceSurfaceType::Cylinder, 2, 1.0e-12);
    EXPECT_EQ(Count(round, FaceSurfaceType::Cylinder), 1);
    EXPECT_NEAR(Volume(round), 4800.0 - 2.0 * CornerArea(3.0) * 40.0, 1.0e-6);
    const auto after = KernelAdapter::EnumerateFaces(made.value);
    const auto rounding =
        std::find_if(after.begin(), after.end(), [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; });
    ASSERT_NE(rounding, after.end());
    EXPECT_NEAR(rounding->area, kPi * 3.0 * 40.0, 1.0e-6);

    // The top is gone with its four edges; every other face and edge is one face or edge still
    const auto before = KernelAdapter::EnumerateFaces(plate);
    const auto edges = KernelAdapter::EnumerateEdges(plate);
    ASSERT_EQ(history.faces.size(), before.size());
    ASSERT_EQ(history.edges.size(), edges.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        const bool isTop = before[i].normal.z > 0.5;
        ASSERT_EQ(history.faces[i].size(), isTop ? 0U : 1U) << "face " << i;
        if (!isTop) {
            const FaceInfo& now = after.at(static_cast<std::size_t>(history.faces[i].front()));
            EXPECT_EQ(now.surfaceType, FaceSurfaceType::Plane);
            EXPECT_NEAR(now.normal.x * before[i].normal.x + now.normal.y * before[i].normal.y + now.normal.z * before[i].normal.z,
                        1.0, 1.0e-9);
        }
    }
    for (std::size_t i = 0; i < edges.size(); ++i) {
        EXPECT_EQ(history.edges[i].size(), IsAt(edges[i].midpoint.z, 20.0) ? 0U : 1U) << "edge " << i;
    }

    // The short end of the plate instead
    FullRoundSpec end = spec;
    end.middle = Faces(plate, [](const FaceInfo& f) { return f.normal.x > 0.9; });
    EXPECT_NEAR(Volume(FullRound(plate, end, FaceSurfaceType::Cylinder, 2, 1.0e-12)), 4800.0 - 2.0 * CornerArea(3.0) * 20.0,
                1.0e-6);
}

TEST(FullRound, RibOnAPlateAndBottomsOfASlotAndAPocket) {
    const Shape base = KernelAdapter::MakeBox(60.0, 40.0, 5.0, {0.0, 0.0, 0.0}).value;
    const Shape ribbed =
        KernelAdapter::Boolean(base, KernelAdapter::MakeBox(40.0, 4.0, 15.0, {10.0, 18.0, 5.0}).value, BooleanOp::Fuse).value;
    const FullRoundSpec rib = Between(
        ribbed, [](const FaceInfo& f) { return IsAt(f.centroid.y, 18.0); },
        [](const FaceInfo& f) { return IsAt(f.centroid.z, 20.0); }, [](const FaceInfo& f) { return IsAt(f.centroid.y, 22.0); });
    const Shape roundRib = FullRound(ribbed, rib, FaceSurfaceType::Cylinder, 2, 1.0e-12);
    EXPECT_NEAR(Volume(roundRib), Volume(ribbed) - 2.0 * CornerArea(2.0) * 40.0, 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(roundRib).size(), KernelAdapter::EnumerateFaces(ribbed).size());

    // In a groove the rounding adds material. A slot is open at both ends, a pocket is closed
    const Shape block = KernelAdapter::MakeBox(60.0, 40.0, 20.0, {0.0, 0.0, 0.0}).value;
    for (const double length : {80.0, 30.0}) {
        const Shape grooved =
            KernelAdapter::Boolean(block, KernelAdapter::MakeBox(length, 8.0, 10.0, {30.0 - 0.5 * length, 16.0, 10.0}).value,
                                   BooleanOp::Cut)
                .value;
        const FullRoundSpec bottom = Between(
            grooved, [](const FaceInfo& f) { return IsAt(f.centroid.y, 16.0); },
            [](const FaceInfo& f) { return f.normal.z > 0.9 && IsAt(f.centroid.z, 10.0); },
            [](const FaceInfo& f) { return IsAt(f.centroid.y, 24.0); });
        const Shape filled = FullRound(grooved, bottom, FaceSurfaceType::Cylinder, 2, 1.0e-12);
        EXPECT_NEAR(Volume(filled), Volume(grooved) + 2.0 * CornerArea(4.0) * std::min(length, 60.0), 1.0e-6) << length;
        EXPECT_EQ(KernelAdapter::EnumerateFaces(filled).size(), KernelAdapter::EnumerateFaces(grooved).size()) << length;
    }
}

TEST(FullRound, SidesThatLeanTowardsEachOther) {
    // 10 wide below, 6 on top, 12 high, 30 long
    const Shape bar =
        KernelAdapter::Extrude(KernelAdapter::MakePolygonFace({{-5.0, 0.0}, {5.0, 0.0}, {3.0, 12.0}, {-3.0, 12.0}}).value,
                               {0.0, 0.0, 1.0}, 30.0)
            .value;
    const FullRoundSpec spec = Between(
        bar, [](const FaceInfo& f) { return f.normal.x < -0.9; }, [](const FaceInfo& f) { return f.normal.y > 0.9; },
        [](const FaceInfo& f) { return f.normal.x > 0.9; });
    const Shape round = FullRound(bar, spec, FaceSurfaceType::Cylinder, 2, 1.0e-12);
    // The circle under the top that touches both sides, and what each upper corner loses outside of it
    const double lean = std::atan(2.0 / 12.0);
    const double radius = 36.0 / (std::sqrt(148.0) - 2.0);
    const double corner = 3.0 * radius - 0.5 * radius * radius * (0.5 * kPi - lean);
    EXPECT_NEAR(Volume(round), 2880.0 - 2.0 * corner * 30.0, 1.0e-6);
    const auto faces = KernelAdapter::EnumerateFaces(round);
    const auto rounding =
        std::find_if(faces.begin(), faces.end(), [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; });
    ASSERT_NE(rounding, faces.end());
    EXPECT_NEAR(rounding->area, radius * (kPi - 2.0 * lean) * 30.0, 1.0e-6);
}

TEST(FullRound, PlateThatGetsThinnerGetsAConeAndATiltedTopACylinder) {
    // 8 thick at x = 0 and 4 at x = 40: the radius changes evenly along the top
    const Shape wedge =
        KernelAdapter::Extrude(KernelAdapter::MakePolygonFace({{0.0, -4.0}, {40.0, -2.0}, {40.0, 2.0}, {0.0, 4.0}}).value,
                               {0.0, 0.0, 1.0}, 20.0)
            .value;
    const Shape cone = FullRound(wedge, PlateTop(wedge), FaceSurfaceType::Cone, 2, 1.0e-12);
    EXPECT_EQ(Count(cone, FaceSurfaceType::Cone), 1);
    EXPECT_LT(Volume(cone), 4800.0 - 2.0 * CornerArea(2.0) * 40.0);
    EXPECT_GT(Volume(cone), 4800.0 - 2.0 * CornerArea(4.0) * 40.0);

    // The top of a plate tilted across it and along it
    const Shape plate = KernelAdapter::MakeBox(40.0, 6.0, 30.0, {0.0, 0.0, 0.0}).value;
    const Shape cutter = KernelAdapter::MakeBox(100.0, 100.0, 40.0, {-50.0, -50.0, 20.0}).value;
    const Shape across = RotateShape(cutter, {{20.0, 3.0, 20.0}, {1.0, 0.0, 0.0}}, 17.0).value;
    const Shape tilted =
        KernelAdapter::Boolean(plate, RotateShape(across, {{20.0, 3.0, 20.0}, {0.0, 1.0, 0.0}}, 11.0).value, BooleanOp::Cut)
            .value;
    const Shape round = FullRound(tilted, PlateTop(tilted), FaceSurfaceType::Cylinder, 2, 1.0e-12);
    EXPECT_EQ(Count(round, FaceSurfaceType::Cylinder), 1);
    EXPECT_LT(Volume(round), Volume(tilted));
    const auto faces = KernelAdapter::EnumerateFaces(round);
    const auto rounding =
        std::find_if(faces.begin(), faces.end(), [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; });
    ASSERT_NE(rounding, faces.end());
    EXPECT_NEAR(rounding->bounds.SizeY(), 6.0, 1.0e-6); // From side to side, whatever the tilt
}

TEST(FullRound, EndOfATubeGetsHalfATorus) {
    FullRoundSpec spec;
    const Shape tube = Tube(0.0, spec);
    const Shape round = FullRound(tube, spec, FaceSurfaceType::Torus, 2, 1.0e-9);
    EXPECT_EQ(Count(round, FaceSurfaceType::Torus), 1);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(round).size(), 4U);
    EXPECT_NEAR(Volume(round), Volume(tube) - 2.0 * CornerArea(3.0) * 2.0 * kPi * 17.0, 1.0e-5);

    // A bore that widens upwards: the wall gets thinner, the rounding is still a torus
    const Shape outer = KernelAdapter::MakeCylinder(20.0, 30.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const Shape cup =
        KernelAdapter::Boolean(outer, KernelAdapter::MakeCone(12.0, 17.0, 40.0, {{0.0, 0.0, -5.0}, {0.0, 0.0, 1.0}}).value,
                               BooleanOp::Cut)
            .value;
    const FullRoundSpec rim = Between(
        cup, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; },
        [](const FaceInfo& f) { return f.centroid.z > 29.0; },
        [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cone; });
    const Shape roundCup = FullRound(cup, rim, FaceSurfaceType::Torus, 2, 1.0e-9);
    EXPECT_EQ(Count(roundCup, FaceSurfaceType::Torus), 1);
    EXPECT_LT(Volume(roundCup), Volume(cup));
}

TEST(FullRound, SeveralFacesOnEachSide) {
    // A wall that goes straight for 40 and then around a quarter circle, 4 thick and 30 high
    const Shape outer = KernelAdapter::MakeCylinder(20.0, 30.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const Shape bore = KernelAdapter::MakeCylinder(16.0, 40.0, {{0.0, 0.0, -5.0}, {0.0, 0.0, 1.0}}).value;
    Shape bow = KernelAdapter::Boolean(outer, bore, BooleanOp::Cut).value;
    bow = KernelAdapter::Boolean(bow, KernelAdapter::MakeBox(60.0, 30.0, 40.0, {-30.0, -30.0, -5.0}).value, BooleanOp::Cut).value;
    bow = KernelAdapter::Boolean(bow, KernelAdapter::MakeBox(30.0, 60.0, 40.0, {-30.0, -30.0, -5.0}).value, BooleanOp::Cut).value;
    const Shape wall =
        KernelAdapter::Boolean(bow, KernelAdapter::MakeBox(4.0, 40.0, 30.0, {16.0, -40.0, 0.0}).value, BooleanOp::Fuse).value;
    const double volume = (kPi * (400.0 - 256.0) / 4.0 + 160.0) * 30.0;
    ASSERT_NEAR(Volume(wall), volume, 1.0e-6);

    const auto isOuter = [](const FaceInfo& f) {
        return f.surfaceType == FaceSurfaceType::Cylinder ? f.bounds.max.x > 18.0 : f.normal.x > 0.9 && f.centroid.y < 0.0;
    };
    const auto isInner = [](const FaceInfo& f) {
        return f.surfaceType == FaceSurfaceType::Cylinder ? f.bounds.max.x < 18.0 : f.normal.x < -0.9 && f.centroid.y < 0.0;
    };
    const FullRoundSpec spec = Between(wall, isOuter, [](const FaceInfo& f) { return f.normal.z > 0.9; }, isInner);
    ASSERT_EQ(spec.firstSide.size(), 2U);
    ASSERT_EQ(spec.secondSide.size(), 2U);
    const auto made = FullRoundFillet(wall, spec);
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_TRUE(IsSound(made.value));
    EXPECT_EQ(Count(made.value, FaceSurfaceType::Cylinder), 3); // Two sides of the bow and the straight rounding
    EXPECT_EQ(Count(made.value, FaceSurfaceType::Torus), 1);
    EXPECT_NEAR(Volume(made.value), volume - 2.0 * CornerArea(2.0) * (40.0 + 0.5 * kPi * 18.0), 1.0e-3);
    EXPECT_LT(JointsOf(made.value, FaceSurfaceType::Torus).angle, 1.0e-9);
    EXPECT_GE(JointsOf(made.value, FaceSurfaceType::Torus).smooth, 3); // Both sides and the straight rounding
}

TEST(FullRound, RadiusThatChangesUnevenlyGivesAFittedSurface) {
    // A plate that gets thinner, under an arched top
    const Shape wedge =
        KernelAdapter::Extrude(KernelAdapter::MakePolygonFace({{0.0, -4.0}, {40.0, -2.0}, {40.0, 2.0}, {0.0, 4.0}}).value,
                               {0.0, 0.0, 1.0}, 20.0)
            .value;
    const Shape above =
        KernelAdapter::Boolean(KernelAdapter::MakeBox(60.0, 20.0, 30.0, {-10.0, -10.0, 10.0}).value,
                               KernelAdapter::MakeCylinder(60.0, 40.0, {{20.0, -20.0, -42.0}, {0.0, 1.0, 0.0}}).value,
                               BooleanOp::Cut)
            .value;
    const Shape arched = KernelAdapter::Boolean(wedge, above, BooleanOp::Cut).value;
    const FullRoundSpec spec = Between(
        arched, [](const FaceInfo& f) { return f.normal.y < -0.9; },
        [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; },
        [](const FaceInfo& f) { return f.normal.y > 0.9; });
    const Shape round = FullRound(arched, spec, FaceSurfaceType::BSpline, 2, 1.0e-6);
    EXPECT_EQ(Count(round, FaceSurfaceType::BSpline), 1);
    EXPECT_LT(Volume(round), Volume(arched) - 2.0 * CornerArea(2.0) * 40.0);
    EXPECT_GT(Volume(round), Volume(arched) - 2.0 * CornerArea(4.0) * 41.0);

    // The result takes a cut and a round fillet
    const auto cut =
        KernelAdapter::Boolean(round, KernelAdapter::MakeBox(6.0, 20.0, 20.0, {17.0, -10.0, 10.0}).value, BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_TRUE(IsSound(cut.value));
    EXPECT_LT(Volume(cut.value), Volume(round) - 100.0);
    const auto isBelow = [](const EdgeInfo& edge) { return IsAt(edge.midpoint.z, 0.0) && std::abs(edge.midpoint.y) > 1.0; };
    const auto filleted = KernelAdapter::FilletEdges(round, Edges(round, isBelow), 1.0);
    ASSERT_TRUE(filleted.ok) << filleted.error;
    EXPECT_TRUE(IsSound(filleted.value));
}

TEST(FullRound, ClosedWallOfUnevenThickness) {
    // The bore is 2 off the middle: the wall is 4 to 8 thick
    FullRoundSpec spec;
    const Shape tube = Tube(2.0, spec);
    const Shape round = FullRound(tube, spec, FaceSurfaceType::BSpline, 2, 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(round).size(), 4U);
    EXPECT_LT(Volume(round), Volume(tube) - 2.0 * CornerArea(2.0) * 2.0 * kPi * 17.0);
    EXPECT_GT(Volume(round), Volume(tube) - 2.0 * CornerArea(4.0) * 2.0 * kPi * 17.0);
}

TEST(FullRound, ResultOfAnExactRoundingTakesCutsAndFilletsAfterwards) {
    const Shape round = FullRound(Plate(), PlateTop(Plate()), FaceSurfaceType::Cylinder, 2, 1.0e-12);
    const auto cut =
        KernelAdapter::Boolean(round, KernelAdapter::MakeBox(10.0, 20.0, 10.0, {15.0, -5.0, 15.0}).value, BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_TRUE(IsSound(cut.value));
    EXPECT_NEAR(Volume(cut.value), Volume(round) - (300.0 - 2.0 * CornerArea(3.0) * 10.0), 1.0e-6);
    const auto filleted = KernelAdapter::FilletEdges(round, Edges(round, IsUpright), 1.0);
    ASSERT_TRUE(filleted.ok) << filleted.error;
    EXPECT_TRUE(IsSound(filleted.value));
    const auto smooth =
        SmoothFilletEdges(round, Edges(round, [](const EdgeInfo& edge) { return IsAt(edge.midpoint.z, 0.0); }), 1.0);
    ASSERT_TRUE(smooth.ok) << smooth.error;
    EXPECT_TRUE(IsSound(smooth.value));
}

TEST(FullRound, RefusesSidesThatAreNoSides) {
    const Shape plate = Plate();
    const FullRoundSpec good = PlateTop(plate);
    const auto refused = [&](const FullRoundSpec& spec) {
        const auto made = FullRoundFillet(plate, spec);
        return !made.ok && !made.error.empty();
    };
    FullRoundSpec same = good;
    same.secondSide = same.middle;
    EXPECT_TRUE(refused(same));
    FullRoundSpec twice = good;
    twice.secondSide = twice.firstSide;
    EXPECT_TRUE(refused(twice));
    FullRoundSpec apart = good; // The bottom does not touch the top
    apart.secondSide = Faces(plate, [](const FaceInfo& f) { return f.normal.z < -0.9; });
    EXPECT_TRUE(refused(apart));
    FullRoundSpec more = good; // A middle face more that does not lie between the sides
    more.middle.push_back(Faces(plate, [](const FaceInfo& f) { return f.normal.z < -0.9; }).front());
    EXPECT_TRUE(refused(more));
    FullRoundSpec empty = good;
    empty.middle.clear();
    EXPECT_TRUE(refused(empty));
    FullRoundSpec wrong = good;
    wrong.firstSide = {99};
    EXPECT_TRUE(refused(wrong));
    // Sides that go apart behind the middle face: no ball between them touches it
    const Shape bar =
        KernelAdapter::Extrude(KernelAdapter::MakePolygonFace({{-5.0, 0.0}, {5.0, 0.0}, {30.0, 12.0}, {-30.0, 12.0}}).value,
                               {0.0, 0.0, 1.0}, 30.0)
            .value;
    const FullRoundSpec flared = Between(
        bar, [](const FaceInfo& f) { return f.normal.x < -0.3 && f.normal.y < -0.3; },
        [](const FaceInfo& f) { return f.normal.y > 0.9; },
        [](const FaceInfo& f) { return f.normal.x > 0.3 && f.normal.y < -0.3; });
    ASSERT_EQ(flared.firstSide.size(), 1U);
    const auto made = FullRoundFillet(bar, flared);
    EXPECT_TRUE(!made.ok || IsSound(made.value)) << made.error;
    EXPECT_FALSE(FullRoundFillet(Shape{}, good).ok);
}

} // namespace
