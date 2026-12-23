// Laying faces of a body out flat.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/unwrap.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

namespace {

using namespace spark3d::kernel;
constexpr double kPi = std::numbers::pi;

Shape Box(double dx, double dy, double dz, const Vec3& at = {}) {
    return KernelAdapter::MakeBox(dx, dy, dz, at).value;
}

Shape Join(BooleanOp op, const Shape& a, const Shape& b) {
    const auto joined = KernelAdapter::Boolean(a, b, op);
    EXPECT_TRUE(joined) << joined.error;
    return joined.value;
}

/// A prism along Z with an L as its base: 30 wide, 35 high, with arms that are 15 thick.
Shape Angle(double height, const Plane3& plane = {}) {
    const auto base = KernelAdapter::MakePolygonFace({{0, 0}, {30, 0}, {30, 15}, {15, 15}, {15, 35}, {0, 35}}, plane);
    EXPECT_TRUE(base) << base.error;
    return KernelAdapter::Extrude(base.value, plane.normal, height).value;
}

std::vector<int> FacesOf(const Shape& body, FaceSurfaceType type) {
    std::vector<int> found;
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == type) {
            found.push_back(face.index);
        }
    }
    return found;
}

int FlatFaceAlong(const Shape& body, const Vec3& normal) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == FaceSurfaceType::Plane &&
            face.normal.x * normal.x + face.normal.y * normal.y + face.normal.z * normal.z > 0.999) {
            return face.index;
        }
    }
    ADD_FAILURE() << "no such face";
    return -1;
}

Unwrapped Unwrap(const Shape& body, const std::vector<int>& faces, const Plane3& place = {}) {
    const auto flat = UnwrapFaces(body, faces, place);
    EXPECT_TRUE(flat) << flat.error;
    if (flat) {
        EXPECT_TRUE(KernelAdapter::Validate(flat.value.shape).isValid);
        EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(flat.value.shape).value.SizeZ(), 0.0, 1.0e-6);
        EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(flat.value.shape).value, flat.value.area,
                    1.0e-6 * flat.value.area);
    }
    return flat.value;
}

int Count(const Shape& shape, EdgeCurveType type) {
    const auto edges = KernelAdapter::EnumerateEdges(shape);
    return static_cast<int>(
        std::count_if(edges.begin(), edges.end(), [&](const EdgeInfo& e) { return e.curveType == type; }));
}

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

/// Which way an L turns: at the corner between its two longest edges below `longest`, the cross product
/// of the directions of the two away from that corner, along `normal` there. Mirroring swaps its sign.
double TurnOf(const Shape& shape, double longest, const std::function<Vec3(const Vec3&)>& normal) {
    auto edges = KernelAdapter::EnumerateEdges(shape);
    std::erase_if(edges, [&](const EdgeInfo& e) { return e.length > longest || e.closed; });
    std::sort(edges.begin(), edges.end(), [](const EdgeInfo& l, const EdgeInfo& r) { return l.length > r.length; });
    if (edges.size() < 2) {
        ADD_FAILURE() << "no L here";
        return 0.0;
    }
    const auto same = [](const Vec3& a, const Vec3& b) {
        return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) < 1.0e-3;
    };
    const EdgeInfo& first = edges[0];
    const EdgeInfo& second = edges[1];
    const bool atStart = same(first.start, second.start) || same(first.start, second.end);
    const Vec3 corner = atStart ? first.start : first.end;
    EXPECT_TRUE(same(corner, second.start) || same(corner, second.end)) << "the longest edges do not meet";
    const Vec3 a = Minus(atStart ? first.end : first.start, corner);
    const Vec3 b = Minus(same(corner, second.start) ? second.end : second.start, corner);
    const Vec3 n = normal(corner);
    const double turn = (a.y * b.z - a.z * b.y) * n.x + (a.z * b.x - a.x * b.z) * n.y + (a.x * b.y - a.y * b.x) * n.z;
    return turn / std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
}

TEST(UnwrapTest, FlatFaceComesBackWithTheSameShape) {
    const Shape body = Box(30, 20, 10);
    const Plane3 place{{100, 50, 7}, {0, 0, 1}, {1, 0, 0}};
    const auto flat = Unwrap(body, {FlatFaceAlong(body, {0, 0, 1})}, place);
    EXPECT_NEAR(flat.area, 600.0, 1.0e-6);
    EXPECT_NEAR(flat.sourceArea, 600.0, 1.0e-6);
    EXPECT_EQ(flat.largestStretch, 0.0);
    EXPECT_EQ(Count(flat.shape, EdgeCurveType::Line), 4);
    const auto box = KernelAdapter::ComputeBoundingBox(flat.shape).value;
    // The middle of the face lies at the origin of the plane.
    EXPECT_NEAR(box.min.x + box.max.x, 200.0, 1.0e-6);
    EXPECT_NEAR(box.min.y + box.max.y, 100.0, 1.0e-6);
    EXPECT_NEAR(box.min.z, 7.0, 1.0e-6);
    EXPECT_NEAR(box.SizeX() * box.SizeY(), 600.0, 1.0e-6);
}

TEST(UnwrapTest, FlatFaceKeepsItsHolesAndArcs) {
    const auto drill = KernelAdapter::MakeCylinder(4.0, 20.0, {{10, 10, -5}, {0, 0, 1}});
    const auto round = KernelAdapter::MakeCylinder(10.0, 20.0, {{30, 0, -5}, {0, 0, 1}});
    const Shape body = Join(BooleanOp::Cut, Join(BooleanOp::Cut, Box(30, 20, 10), drill.value), round.value);
    const auto flat = Unwrap(body, {FlatFaceAlong(body, {0, 0, 1})});
    EXPECT_NEAR(flat.area, 600.0 - kPi * 16.0 - kPi * 25.0, 1.0e-6);
    const auto edges = KernelAdapter::EnumerateEdges(flat.shape);
    ASSERT_EQ(edges.size(), 6u);
    EXPECT_EQ(Count(flat.shape, EdgeCurveType::Circle), 2) << "the hole and the rounded corner";
    for (const auto& edge : edges) {
        if (edge.curveType == EdgeCurveType::Circle) {
            EXPECT_NEAR(edge.radius, edge.closed ? 4.0 : 10.0, 1.0e-6);
        }
    }
}

TEST(UnwrapTest, HalfCylinderBecomesARectangle) {
    const auto full = KernelAdapter::MakeCylinder(20.0, 50.0);
    const Shape half = Join(BooleanOp::Common, full.value, Box(60, 30, 50, {-30, 0, 0}));
    const auto flat = Unwrap(half, FacesOf(half, FaceSurfaceType::Cylinder));
    EXPECT_NEAR(flat.area, kPi * 20.0 * 50.0, 1.0e-6);
    EXPECT_NEAR(flat.sourceArea, flat.area, 1.0e-6);
    const auto box = KernelAdapter::ComputeBoundingBox(flat.shape).value;
    EXPECT_NEAR(box.SizeX(), kPi * 20.0, 1.0e-6) << "U of the cylinder runs around it, and along X when flat";
    EXPECT_NEAR(box.SizeY(), 50.0, 1.0e-6);
    EXPECT_NEAR(box.min.x, -kPi * 10.0, 1.0e-6);
    EXPECT_EQ(Count(flat.shape, EdgeCurveType::Line), 4);
    EXPECT_EQ(flat.largestStretch, 0.0);
}

TEST(UnwrapTest, FullCylinderIsCutAtItsSeam) {
    const auto body = KernelAdapter::MakeCylinder(20.0, 50.0);
    const auto flat = Unwrap(body.value, FacesOf(body.value, FaceSurfaceType::Cylinder));
    EXPECT_NEAR(flat.area, 2.0 * kPi * 20.0 * 50.0, 1.0e-6);
    const auto box = KernelAdapter::ComputeBoundingBox(flat.shape).value;
    EXPECT_NEAR(box.SizeX(), 2.0 * kPi * 20.0, 1.0e-6);
    EXPECT_NEAR(box.SizeY(), 50.0, 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 4u);
    EXPECT_EQ(Count(flat.shape, EdgeCurveType::Line), 4);
}

TEST(UnwrapTest, CylinderKeepsARoundHoleInItsSide) {
    const auto full = KernelAdapter::MakeCylinder(20.0, 50.0);
    for (const Vec3& toward : {Vec3{0, 1, 0}, Vec3{1, 0, 0}}) { // The second hole lies across the seam
        const auto drill = KernelAdapter::MakeCylinder(5.0, 30.0, {{0, 0, 25}, toward});
        const Shape body = Join(BooleanOp::Cut, full.value, drill.value);
        std::vector<int> side;
        for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
            if (face.surfaceType == FaceSurfaceType::Cylinder && face.area > 1000.0) {
                side.push_back(face.index);
            }
        }
        ASSERT_EQ(side.size(), 1u);
        const auto flat = Unwrap(body, side);
        EXPECT_NEAR(flat.area, flat.sourceArea, 1.0e-3);
        EXPECT_LT(flat.area, 2.0 * kPi * 20.0 * 50.0 - 78.0);
        EXPECT_GT(flat.area, 2.0 * kPi * 20.0 * 50.0 - 82.0);
        const auto box = KernelAdapter::ComputeBoundingBox(flat.shape).value;
        EXPECT_NEAR(box.SizeX(), 2.0 * kPi * 20.0, 1.0e-6);
        EXPECT_NEAR(box.SizeY(), 50.0, 1.0e-6);
    }
}

TEST(UnwrapTest, SlantedCutKeepsItsLengthsAndAreas) {
    // A cylinder cut off by the plane z = 30 - x / 2. The upper border of its side is a wave when flat.
    const auto full = KernelAdapter::MakeCylinder(20.0, 50.0);
    const Plane3 slanted{{0, 0, 30}, {0.5, 0, 1}, {0, 1, 0}};
    const auto lid = KernelAdapter::MakePolygonFace({{-100, -100}, {100, -100}, {100, 100}, {-100, 100}}, slanted);
    const Shape body = Join(BooleanOp::Cut, full.value, KernelAdapter::Extrude(lid.value, slanted.normal, 100.0).value);
    const auto side = Unwrap(body, FacesOf(body, FaceSurfaceType::Cylinder));
    EXPECT_NEAR(side.area, 2.0 * kPi * 20.0 * 30.0, 1.0e-4);
    EXPECT_EQ(side.largestStretch, 0.0);
    const auto bounds = KernelAdapter::ComputeBoundingBox(side.shape).value;
    EXPECT_NEAR(bounds.SizeX(), 2.0 * kPi * 20.0, 1.0e-6);
    EXPECT_NEAR(bounds.SizeY(), 40.0, 1.0e-5);
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == FaceSurfaceType::Plane && face.normal.x > 0.1) {
            const auto top = Unwrap(body, {face.index});
            EXPECT_NEAR(top.area, kPi * 400.0 * std::sqrt(1.25), 1.0e-4) << "an ellipse";
            const auto size = KernelAdapter::ComputeBoundingBox(top.shape).value;
            EXPECT_NEAR(std::max(size.SizeX(), size.SizeY()), 40.0 * std::sqrt(1.25), 1.0e-5);
            EXPECT_NEAR(std::min(size.SizeX(), size.SizeY()), 40.0, 1.0e-5);
        }
    }
}

TEST(UnwrapTest, ConeBecomesAPieceOfARing) {
    const auto body = KernelAdapter::MakeCone(20.0, 10.0, 30.0);
    const double slant = std::sqrt(30.0 * 30.0 + 10.0 * 10.0);
    const auto flat = Unwrap(body.value, FacesOf(body.value, FaceSurfaceType::Cone));
    EXPECT_NEAR(flat.area, kPi * 30.0 * slant, 1.0e-6);
    EXPECT_NEAR(flat.sourceArea, flat.area, 1.0e-6);
    std::vector<double> radii;
    for (const auto& edge : KernelAdapter::EnumerateEdges(flat.shape)) {
        if (edge.curveType == EdgeCurveType::Circle) {
            radii.push_back(edge.radius);
        } else {
            EXPECT_EQ(edge.curveType, EdgeCurveType::Line);
            EXPECT_NEAR(edge.length, slant, 1.0e-6);
        }
    }
    std::sort(radii.begin(), radii.end());
    ASSERT_EQ(radii.size(), 2u);
    EXPECT_NEAR(radii[0], slant, 1.0e-6);
    EXPECT_NEAR(radii[1], 2.0 * slant, 1.0e-6);
}

TEST(UnwrapTest, PointedConeBecomesASector) {
    const auto body = KernelAdapter::MakeCone(20.0, 0.0, 30.0);
    const auto flat = Unwrap(body.value, FacesOf(body.value, FaceSurfaceType::Cone));
    EXPECT_NEAR(flat.area, kPi * 20.0 * std::sqrt(1300.0), 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 3u);
}

TEST(UnwrapTest, SidesOfARoundedBoxBecomeOneStrip) {
    const Shape box = Box(40, 30, 10);
    std::vector<int> upright;
    for (const auto& edge : KernelAdapter::EnumerateEdges(box)) {
        if (std::abs(edge.end.z - edge.start.z) > 9.0) {
            upright.push_back(edge.index);
        }
    }
    const auto body = KernelAdapter::FilletEdges(box, upright, 5.0);
    ASSERT_TRUE(body) << body.error;
    std::vector<int> sides;
    for (const auto& face : KernelAdapter::EnumerateFaces(body.value)) {
        if (std::abs(face.normal.z) < 0.5) {
            sides.push_back(face.index);
        }
    }
    ASSERT_EQ(sides.size(), 8u);
    const double around = 2.0 * (30.0 + 20.0) + 2.0 * kPi * 5.0;
    const auto flat = Unwrap(body.value, sides);
    EXPECT_NEAR(flat.area, around * 10.0, 1.0e-6);
    EXPECT_EQ(flat.largestStretch, 0.0);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(flat.shape).size(), 8u) << "one flat face for each face";
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 25u) << "neighbors share their edge";
    const auto bounds = KernelAdapter::ComputeBoundingBox(flat.shape).value;
    EXPECT_NEAR(std::max(bounds.SizeX(), bounds.SizeY()), around, 1.0e-6);
    EXPECT_NEAR(std::min(bounds.SizeX(), bounds.SizeY()), 10.0, 1.0e-6);
}

TEST(UnwrapTest, BoxOpensIntoACross) {
    const Shape body = Box(30, 20, 10);
    const auto flat = Unwrap(body, {0, 1, 2, 3, 4, 5});
    EXPECT_NEAR(flat.area, 2.0 * (600.0 + 300.0 + 200.0), 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(flat.shape).size(), 6u);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 19u);
}

TEST(UnwrapTest, FacesAtACornerStayOneFlatFaceEach) {
    const Shape body = Box(30, 20, 10);
    std::vector<int> corner;
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.normal.x + face.normal.y + face.normal.z > 0.5) {
            corner.push_back(face.index);
        }
    }
    const auto flat = Unwrap(body, corner);
    EXPECT_NEAR(flat.area, 600.0 + 300.0 + 200.0, 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(flat.shape).size(), 3u);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 10u) << "the third edge at the corner is cut open";
}

TEST(UnwrapTest, PartOfASphereStretchesALittle) {
    const auto ball = KernelAdapter::MakeSphere(50.0);
    const Shape body = Join(BooleanOp::Common, ball.value, Box(40, 40, 60, {-20, -20, 0}));
    const auto flat = Unwrap(body, FacesOf(body, FaceSurfaceType::Sphere));
    EXPECT_NEAR(flat.area, flat.sourceArea, 0.02 * flat.sourceArea);
    EXPECT_GT(flat.largestStretch, 0.002);
    EXPECT_LT(flat.largestStretch, 0.05);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(flat.shape).size(), 1u);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 4u) << "the four corners stay corners";
    const auto bounds = KernelAdapter::ComputeBoundingBox(flat.shape).value;
    EXPECT_NEAR(bounds.SizeX(), bounds.SizeY(), 0.01 * bounds.SizeX());
    EXPECT_GT(bounds.SizeX(), 40.0);
    EXPECT_LT(bounds.SizeX(), 43.0);
}

TEST(UnwrapTest, LiesOnThePlaneThatIsGiven) {
    const auto full = KernelAdapter::MakeCylinder(20.0, 50.0);
    const Shape half = Join(BooleanOp::Common, full.value, Box(60, 30, 50, {-30, 0, 0}));
    const auto flat = UnwrapFaces(half, FacesOf(half, FaceSurfaceType::Cylinder), {{5, 6, 7}, {1, 0, 0}, {0, 1, 0}});
    ASSERT_TRUE(flat) << flat.error;
    const auto box = KernelAdapter::ComputeBoundingBox(flat.value.shape).value;
    EXPECT_NEAR(box.min.x, 5.0, 1.0e-6);
    EXPECT_NEAR(box.SizeX(), 0.0, 1.0e-6);
    EXPECT_NEAR(box.SizeY(), kPi * 20.0, 1.0e-6) << "U runs along the X direction of the plane";
    EXPECT_NEAR(box.SizeZ(), 50.0, 1.0e-6);
    EXPECT_NEAR(box.min.y + box.max.y, 12.0, 1.0e-6);
    EXPECT_NEAR(box.min.z + box.max.z, 14.0, 1.0e-6);

    // On the side of a sphere, U runs to the east. The patch is 20 wide and about 43 high.
    const auto ball = KernelAdapter::MakeSphere(50.0);
    const Shape patch = Join(BooleanOp::Common, ball.value, Box(20, 30, 40, {-10, 30, -20}));
    ASSERT_EQ(FacesOf(patch, FaceSurfaceType::Sphere).size(), 1u);
    const auto round = Unwrap(patch, FacesOf(patch, FaceSurfaceType::Sphere));
    const auto bounds = KernelAdapter::ComputeBoundingBox(round.shape).value;
    EXPECT_NEAR(bounds.SizeX(), 20.3, 0.5);
    EXPECT_NEAR(bounds.SizeY(), 43.0, 1.5);
    EXPECT_NEAR(bounds.min.x + bounds.max.x, 0.0, 0.5);
    EXPECT_NEAR(bounds.min.y + bounds.max.y, 0.0, 0.5);
}

TEST(UnwrapTest, HalfASphereStretchesMore) {
    const auto ball = KernelAdapter::MakeSphere(50.0);
    const Shape body = Join(BooleanOp::Common, ball.value, Box(120, 120, 60, {-60, -60, 0}));
    const auto flat = Unwrap(body, FacesOf(body, FaceSurfaceType::Sphere));
    EXPECT_NEAR(flat.area, flat.sourceArea, 0.25 * flat.sourceArea);
    EXPECT_GT(flat.largestStretch, 0.1);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 1u) << "the rim has no corner";
}

TEST(UnwrapTest, RingAroundASphereBecomesAFlatRing) {
    const auto ball = KernelAdapter::MakeSphere(50.0);
    const Shape body = Join(BooleanOp::Common, ball.value, Box(200, 200, 20, {-100, -100, 10}));
    const auto flat = Unwrap(body, FacesOf(body, FaceSurfaceType::Sphere));
    EXPECT_NEAR(flat.sourceArea, 2.0 * kPi * 50.0 * 20.0, 1.0e-3);
    EXPECT_NEAR(flat.area, flat.sourceArea, 0.03 * flat.sourceArea);
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 2u) << "the outline and the hole";
    EXPECT_LT(flat.largestStretch, 0.3);
}

TEST(UnwrapTest, RoundedCornerOfABox) {
    const Shape box = Box(40, 40, 40);
    std::vector<int> all;
    for (const auto& edge : KernelAdapter::EnumerateEdges(box)) {
        all.push_back(edge.index);
    }
    const auto body = KernelAdapter::FilletEdges(box, all, 8.0);
    ASSERT_TRUE(body) << body.error;
    // The round corner at the far end, and the three rounded edges that run into it.
    std::vector<int> corner;
    for (const auto& face : KernelAdapter::EnumerateFaces(body.value)) {
        const bool isBall = face.surfaceType == FaceSurfaceType::Sphere && face.centroid.x > 30 &&
                            face.centroid.y > 30 && face.centroid.z > 30;
        const int far =
            (face.centroid.x > 30 ? 1 : 0) + (face.centroid.y > 30 ? 1 : 0) + (face.centroid.z > 30 ? 1 : 0);
        if (isBall || (face.surfaceType == FaceSurfaceType::Cylinder && far == 2)) {
            corner.push_back(face.index);
        }
    }
    ASSERT_EQ(corner.size(), 4u);
    const auto flat = Unwrap(body.value, corner);
    const double expected = 3.0 * 24.0 * kPi * 4.0 + kPi * 32.0;
    EXPECT_NEAR(flat.sourceArea, expected, 1.0e-3);
    EXPECT_NEAR(flat.area, expected, 0.03 * expected);
    EXPECT_GT(flat.largestStretch, 0.01);
    EXPECT_LT(flat.largestStretch, 0.35);
}

TEST(UnwrapTest, IsNotMirrored) {
    const Plane3 place{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
    const auto up = [](const Vec3&) { return Vec3{0, 0, 1}; };
    // A flat L, seen from above and from below.
    const Shape angle = Angle(10.0);
    for (const double side : {1.0, -1.0}) {
        const int face = FlatFaceAlong(angle, {0, 0, side});
        const double before = TurnOf(KernelAdapter::GetFaceSubShape(angle, face).value, 100.0,
                                     [&](const Vec3&) { return Vec3{0, 0, side}; });
        const auto flat = Unwrap(angle, {face}, place);
        EXPECT_NEAR(TurnOf(flat.shape, 100.0, up), before, 1.0e-6);
        EXPECT_NEAR(std::abs(before), 35.0 * 30.0, 1.0e-6);
    }
    // An L cut into the side of a cylinder.
    const auto tube = KernelAdapter::MakeCylinder(40.0, 60.0);
    const Shape notched = Join(BooleanOp::Cut, tube.value, Angle(100.0, {{-15, 0, 45}, {0, 1, 0}, {1, 0, 0}}));
    for (const auto& face : KernelAdapter::EnumerateFaces(notched)) {
        if (face.surfaceType == FaceSurfaceType::Cylinder) {
            const double before = TurnOf(KernelAdapter::GetFaceSubShape(notched, face.index).value, 50.0,
                                         [](const Vec3& at) { return Vec3{at.x, at.y, 0}; });
            EXPECT_GT(std::abs(before), 900.0);
            const auto flat = Unwrap(notched, {face.index}, place);
            EXPECT_NEAR(TurnOf(flat.shape, 50.0, up), before, 0.25 * std::abs(before));
        }
    }
    // An L on a sphere.
    const auto ball = KernelAdapter::MakeSphere(60.0);
    const Shape patch = Join(BooleanOp::Common, ball.value, Angle(100.0, {{-12, -15, 0}, {0, 0, 1}, {1, 0, 0}}));
    const auto round = FacesOf(patch, FaceSurfaceType::Sphere);
    ASSERT_EQ(round.size(), 1u);
    const double before =
        TurnOf(KernelAdapter::GetFaceSubShape(patch, round[0]).value, 100.0, [](const Vec3& at) { return at; });
    const auto flat = Unwrap(patch, round, place);
    EXPECT_GT(std::abs(before), 500.0);
    EXPECT_NEAR(TurnOf(flat.shape, 100.0, up), before, 0.25 * std::abs(before));
    EXPECT_EQ(KernelAdapter::EnumerateEdges(flat.shape).size(), 6u);
}

TEST(UnwrapTest, ResultCanBeExtruded) {
    const auto ball = KernelAdapter::MakeSphere(50.0);
    const Shape patch = Join(BooleanOp::Common, ball.value, Box(40, 40, 60, {-20, -20, 0}));
    const auto tube = KernelAdapter::MakeCylinder(20.0, 50.0);
    const auto drill = KernelAdapter::MakeCylinder(5.0, 30.0, {{0, 0, 25}, {0, 1, 0}});
    const Shape drilled = Join(BooleanOp::Cut, tube.value, drill.value);
    const std::vector<std::pair<Shape, std::vector<int>>> cases{
        {patch, FacesOf(patch, FaceSurfaceType::Sphere)},
        {drilled, {KernelAdapter::EnumerateFaces(drilled).front().index}},
    };
    for (const auto& [body, faces] : cases) {
        const auto flat = Unwrap(body, faces);
        const auto solid = KernelAdapter::Extrude(flat.shape, {0, 0, 1}, 2.0);
        ASSERT_TRUE(solid) << solid.error;
        const auto report = KernelAdapter::Validate(solid.value);
        EXPECT_TRUE(report.isValid);
        EXPECT_EQ(report.solidCount, 1);
        EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, 2.0 * flat.area, 1.0e-6 * flat.area);
    }
}

TEST(UnwrapTest, RefusesWhatCannotLieFlat) {
    const Shape box = Box(30, 20, 10);
    EXPECT_EQ(UnwrapFaces(box, {}, {}).error, "Select at least one face");
    EXPECT_EQ(UnwrapFaces(box, {6}, {}).error, "A face is missing");
    EXPECT_EQ(UnwrapFaces(box, {FlatFaceAlong(box, {0, 0, 1}), FlatFaceAlong(box, {0, 0, -1})}, {}).error,
              "The faces must meet along shared edges");

    const char* closed = "The faces go all the way around. Leave some out, so that they can be laid flat";
    const auto ball = KernelAdapter::MakeSphere(20.0);
    EXPECT_EQ(UnwrapFaces(ball.value, {0}, {}).error, closed);
    const auto ring = KernelAdapter::MakeTorus(30.0, 5.0);
    EXPECT_EQ(UnwrapFaces(ring.value, {0}, {}).error, closed);
    const auto can = KernelAdapter::MakeCylinder(10.0, 20.0);
    EXPECT_EQ(UnwrapFaces(can.value, {0, 1, 2}, {}).error, closed);

    // The two walls in the inner corner of an L fold out onto the same place beside its top.
    const Shape angle = Angle(10.0);
    std::vector<int> inner{FlatFaceAlong(angle, {0, 0, 1})};
    for (const auto& face : KernelAdapter::EnumerateFaces(angle)) {
        if (std::abs(face.centroid.x - 15.0) + std::abs(face.centroid.y - 25.0) < 1.0e-6 ||
            std::abs(face.centroid.x - 22.5) + std::abs(face.centroid.y - 15.0) < 1.0e-6) {
            inner.push_back(face.index);
        }
    }
    ASSERT_EQ(inner.size(), 3u);
    EXPECT_EQ(UnwrapFaces(angle, inner, {}).error,
              "The faces would lie on top of each other when laid flat. Choose fewer faces");
}

} // namespace
