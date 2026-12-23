// Blends between edges, matching a surface to another one, and the check of how smoothly faces meet.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/surface_blend.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/surface_smoothness.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace spark3d::kernel;

namespace {

constexpr double kPi = std::numbers::pi;
const Plane3 kGround{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
const Plane3 kFront{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}}; // The second axis runs down

ProfileCurve Line(Vec2 a, Vec2 b) {
    return {SketchCurveKind::Line, {a, b}, 0.0};
}
Shape Must(const Result<Shape>& result) {
    EXPECT_TRUE(result.ok) << result.error;
    return result.value;
}
double Area(const Shape& shape) {
    return KernelAdapter::ComputeSurfaceArea(shape).value;
}
int FaceCount(const Shape& shape) {
    return static_cast<int>(KernelAdapter::EnumerateFaces(shape).size());
}
int EdgeAt(const Shape& shape, Vec3 at) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (std::hypot(edge.midpoint.x - at.x, edge.midpoint.y - at.y, edge.midpoint.z - at.z) < 1.0e-3) {
            return edge.index;
        }
    }
    ADD_FAILURE() << "no edge at " << at.x << ", " << at.y << ", " << at.z;
    return -1;
}
/// A flat surface from `a` to `b` in the plane of X and Z, drawn out along Y.
Shape Strip(Vec2 a, Vec2 b, double length) {
    return Must(ExtrudeLines(Must(MakeLines({Line({a.u, -a.v}, {b.u, -b.v})}, kFront)), {0, length, 0}));
}
/// A tube around Z.
Shape Tube(double radius, double from, double to) {
    const Plane3 plane{{0, 0, from}, {0, 0, 1}, {1, 0, 0}};
    return Must(ExtrudeLines(Must(MakeLines({{SketchCurveKind::Circle, {{0, 0}}, radius}}, plane)), {0, 0, to - from}));
}
/// Part of a tube along Y with the ground as its lowest place, from X = 0 to a turn of `degrees`.
Shape Bowl(double radius, double length, double degrees) {
    const Shape line = Must(MakeLines({Line({0, 0}, {0, length})}, kGround));
    return Must(RevolveLines(line, {{0, 0, radius}, {0, -1, 0}}, degrees));
}
int RoundEdgeAt(const Shape& shape, double z) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (std::abs(edge.start.z - z) < 1.0e-6 && std::abs(edge.end.z - z) < 1.0e-6 && std::abs(edge.midpoint.z - z) < 1.0e-6) {
            return edge.index;
        }
    }
    ADD_FAILURE() << "no edge at the height " << z;
    return -1;
}

/// The seams between the last body and the others.
std::vector<Seam> SeamsWithLast(const std::vector<Shape>& bodies) {
    const auto all = CheckSmoothness(bodies, {});
    EXPECT_TRUE(all.ok) << all.error;
    std::vector<Seam> seams;
    const int last = static_cast<int>(bodies.size()) - 1;
    for (const auto& seam : all.value) {
        if ((seam.body == last) != (seam.otherBody == last)) {
            seams.push_back(seam);
        }
    }
    return seams;
}
void ExpectSeams(const std::vector<Shape>& bodies, std::size_t count, Smoothness wanted, const std::string& what) {
    const auto seams = SeamsWithLast(bodies);
    EXPECT_EQ(seams.size(), count) << what;
    for (const auto& seam : seams) {
        ASSERT_TRUE(seam.smoothness) << what << ": gap " << seam.gap;
        EXPECT_GE(*seam.smoothness, wanted) << what << ": gap " << seam.gap << ", angle " << seam.angleDegrees << ", bend "
                                            << seam.bendChange;
        EXPECT_LT(seam.gap, 1.0e-3) << what;
    }
}

constexpr std::array kAll{Smoothness::Touching, Smoothness::Tangent, Smoothness::Curvature, Smoothness::Flowing};

} // namespace

TEST(SurfaceBlendTest, JoinsTwoFlatSurfaces) {
    const Shape low = Strip({-20, 0}, {0, 0}, 30);
    const Shape high = Strip({40, 20}, {60, 20}, 30);
    for (const auto smoothness : kAll) {
        const auto blend = Must(BlendEdges({low, {EdgeAt(low, {0, 15, 0})}, smoothness}, {high, {EdgeAt(high, {40, 15, 20})}, smoothness}));
        EXPECT_EQ(FaceCount(blend), 1);
        ExpectSeams({low, high, blend}, 2, smoothness, "smoothness " + std::to_string(static_cast<int>(smoothness)));
        if (smoothness == Smoothness::Touching) {
            EXPECT_NEAR(Area(blend), 30.0 * std::hypot(40.0, 20.0), 1.0e-3);
        } else {
            EXPECT_GT(Area(blend), 30.0 * std::hypot(40.0, 20.0) + 1.0);
        }
    }
}

TEST(SurfaceBlendTest, TakesOverTheBendOfRoundSurfaces) {
    const Shape bowl = Bowl(25, 30, 40);
    const double turn = 40.0 * kPi / 180.0;
    const Vec3 rim{25.0 * std::sin(turn), 15, 25.0 * (1.0 - std::cos(turn))};
    int edge = -1;
    for (const auto& e : KernelAdapter::EnumerateEdges(bowl)) {
        if (std::hypot(std::abs(e.midpoint.x) - rim.x, e.midpoint.z - rim.z) < 1.0e-3) {
            edge = e.index;
        }
    }
    ASSERT_GE(edge, 0);
    const Shape high = Strip({60, 40}, {80, 45}, 30);
    const auto tangent = Must(BlendEdges({bowl, {edge}, Smoothness::Tangent}, {high, {EdgeAt(high, {60, 15, 40})}, Smoothness::Tangent}));
    const auto seams = SeamsWithLast({bowl, high, tangent});
    ASSERT_EQ(seams.size(), 2u);
    EXPECT_EQ(std::min(*seams[0].smoothness, *seams[1].smoothness), Smoothness::Tangent) << "tangent only, so the bend jumps";
    for (const auto smoothness : {Smoothness::Curvature, Smoothness::Flowing}) {
        const auto blend = Must(BlendEdges({bowl, {edge}, smoothness}, {high, {EdgeAt(high, {60, 15, 40})}, smoothness}));
        ExpectSeams({bowl, high, blend}, 2, smoothness, "bowl");
    }
}

TEST(SurfaceBlendTest, JoinsTwoTubes) {
    const Shape wide = Tube(20, 0, 10);
    const Shape narrow = Tube(8, 40, 60);
    for (const auto smoothness : kAll) {
        const auto blend = Must(BlendEdges({wide, {RoundEdgeAt(wide, 10)}, smoothness}, {narrow, {RoundEdgeAt(narrow, 40)}, smoothness}));
        ExpectSeams({wide, narrow, blend}, 2, smoothness, "tubes " + std::to_string(static_cast<int>(smoothness)));
        if (smoothness == Smoothness::Touching) {
            EXPECT_NEAR(Area(blend), kPi * 28.0 * std::hypot(12.0, 30.0), 0.01) << "a cone";
        }
    }
}

TEST(SurfaceBlendTest, WorksOnSurfacesThatBendBothWaysAndLieAtASlant) {
    // A zone of a ball, whose rim lies at a height of 12
    const double low = std::asin(12.0 / 20.0);
    ProfileCurve arc{SketchCurveKind::Arc, {{0, 0}, {20, 0}, {20 * std::cos(low), 20 * std::sin(low)}}, 0.0};
    const Plane3 upright{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}}; // Its second axis is Z
    const Shape ball = Must(RevolveLines(Must(MakeLines({arc}, upright)), {{0, 0, 0}, {0, 0, 1}}, 360.0));
    const Shape tube = Tube(6, 30, 40);
    for (const auto smoothness : {Smoothness::Tangent, Smoothness::Curvature, Smoothness::Flowing}) {
        const auto blend = Must(BlendEdges({ball, {RoundEdgeAt(ball, 12)}, smoothness}, {tube, {RoundEdgeAt(tube, 30)}, smoothness}));
        ExpectSeams({ball, tube, blend}, 2, smoothness, "ball " + std::to_string(static_cast<int>(smoothness)));
    }
    // An arc drawn out at a slant: the edge does not run square to the straight lines of the surface.
    ProfileCurve bow{SketchCurveKind::Arc, {{0, 0}, {30, 0}, {0, 30}}, 0.0};
    const Shape slanted = Must(ExtrudeLines(Must(MakeLines({bow}, kGround)), {10, -8, -20}));
    ProfileCurve wider{SketchCurveKind::Arc, {{0, 0}, {45, 0}, {0, 45}}, 0.0};
    const Shape above = Must(ExtrudeLines(Must(MakeLines({wider}, {{0, 0, 25}, {0, 0, 1}, {1, 0, 0}})), {5, 5, 15}));
    const double c = 2.0 / kPi; // The center of a quarter circle, counted by its length
    const int from = EdgeAt(slanted, {30 * c, 30 * c, 0});
    const int to = EdgeAt(above, {45 * c, 45 * c, 25});
    for (const auto smoothness : {Smoothness::Tangent, Smoothness::Curvature, Smoothness::Flowing}) {
        const auto blend = Must(BlendEdges({slanted, {from}, smoothness}, {above, {to}, smoothness}));
        ExpectSeams({slanted, above, blend}, 2, smoothness, "slant " + std::to_string(static_cast<int>(smoothness)));
        const auto matched = Must(MatchEdge(above, to, slanted, from, {smoothness, 0.8}));
        ExpectSeams({slanted, matched}, 1, smoothness, "slanted match " + std::to_string(static_cast<int>(smoothness)));
    }
}

TEST(SurfaceBlendTest, FollowsSeveralEdges) {
    // Square to round: corners allow no more than touching.
    const Shape square = Must(MakeLines({Line({-20, -20}, {20, -20}), Line({20, -20}, {20, 20}), Line({20, 20}, {-20, 20}),
                                         Line({-20, 20}, {-20, -20})},
                                        kGround));
    const Shape box = Must(ExtrudeLines(square, {0, 0, -10}));
    std::vector<int> top;
    for (const auto& edge : KernelAdapter::EnumerateEdges(box)) {
        if (std::abs(edge.start.z) < 1.0e-6 && std::abs(edge.end.z) < 1.0e-6) {
            top.push_back(edge.index);
        }
    }
    ASSERT_EQ(top.size(), 4u);
    const Shape tube = Tube(10, 30, 40);
    const int ring = RoundEdgeAt(tube, 30);
    const auto blend = Must(BlendEdges({box, top, Smoothness::Touching}, {tube, {ring}, Smoothness::Curvature}));
    EXPECT_EQ(FaceCount(blend), 4);
    EXPECT_EQ(CountConnectedParts(blend), 1);
    ExpectSeams({tube, blend}, 4, Smoothness::Curvature, "at the tube");
    EXPECT_FALSE(BlendEdges({box, top, Smoothness::Tangent}, {tube, {ring}, Smoothness::Tangent}).ok);
    // One side has a single edge, the other one two in a row.
    const Shape bent = Must(ExtrudeLines(Must(MakeLines({Line({0, 0}, {12, 0}), Line({12, 0}, {40, 0})}, kGround)), {0, -10, 0}));
    const Shape plain = Must(ExtrudeLines(Must(MakeLines({Line({0, 30}, {40, 30})}, kGround)), {0, 10, 0}));
    const auto joined = Must(BlendEdges({bent, {EdgeAt(bent, {6, 0, 0}), EdgeAt(bent, {26, 0, 0})}}, {plain, {EdgeAt(plain, {20, 30, 0})}}));
    EXPECT_NEAR(Area(joined), 40.0 * 30.0, 1.0e-3) << "flat, and not twisted";
    EXPECT_EQ(FaceCount(joined), 2);
}

TEST(SurfaceBlendTest, SaysWhatIsWrong) {
    const Shape low = Strip({-20, 0}, {0, 0}, 30);
    const Shape tube = Tube(10, 30, 40);
    const int edge = EdgeAt(low, {0, 15, 0});
    EXPECT_FALSE(BlendEdges({low, {}}, {low, {edge}}).ok);
    EXPECT_FALSE(BlendEdges({low, {99}}, {low, {edge}}).ok);
    EXPECT_FALSE(BlendEdges({low, {edge}}, {tube, {RoundEdgeAt(tube, 30)}}).ok) << "open to closed";
    EXPECT_FALSE(BlendEdges({low, {edge, EdgeAt(low, {-20, 15, 0})}}, {low, {edge}}).ok) << "edges apart";
    EXPECT_FALSE(BlendEdges({low, {edge}, Smoothness::Tangent, 9.0}, {low, {EdgeAt(low, {-20, 15, 0})}}).ok);
}

TEST(SurfaceMatchTest, MeetsTheOtherSurface) {
    const Shape wall = Strip({0, 0}, {30, 0}, 40);
    // Starts near the edge of the wall, but higher and tilted.
    const Shape skew = Strip({31, 2}, {70, 15}, 40);
    const int edge = EdgeAt(skew, {31, 20, 2});
    const int goal = EdgeAt(wall, {30, 20, 0});
    for (const auto smoothness : kAll) {
        const auto matched = Must(MatchEdge(skew, edge, wall, goal, {smoothness}));
        EXPECT_EQ(FaceCount(matched), 1);
        ExpectSeams({wall, matched}, 1, smoothness, "match " + std::to_string(static_cast<int>(smoothness)));
        // The far end stays where it was.
        EXPECT_GE(EdgeAt(matched, {70, 20, 15}), 0);
    }
    const auto near = Must(MatchEdge(skew, edge, wall, goal, {Smoothness::Curvature, 0.4}));
    ExpectSeams({wall, near}, 1, Smoothness::Curvature, "short reach");
}

TEST(SurfaceMatchTest, WorksOnTubesAndCurvedSurfaces) {
    const Shape low = Tube(20, 0, 10);
    const Shape high = Tube(16, 12, 40);
    const auto matched = Must(MatchEdge(high, RoundEdgeAt(high, 12), low, RoundEdgeAt(low, 10), {Smoothness::Curvature}));
    ExpectSeams({low, matched}, 1, Smoothness::Curvature, "tubes");
    EXPECT_GE(RoundEdgeAt(matched, 40), 0);

    const Shape bowl = Bowl(25, 30, 40);
    int rim = -1;
    double side = 1.0;
    for (const auto& e : KernelAdapter::EnumerateEdges(bowl)) {
        if (e.midpoint.z > 3.0 && std::abs(e.midpoint.y - 15.0) < 1.0e-3) {
            rim = e.index;
            side = e.midpoint.x > 0 ? 1.0 : -1.0;
        }
    }
    const Shape wing = Strip({side * 18, 7}, {side * 50, 20}, 30);
    const auto bent = Must(MatchEdge(wing, EdgeAt(wing, {side * 18, 15, 7}), bowl, rim, {Smoothness::Flowing}));
    ExpectSeams({bowl, bent}, 1, Smoothness::Flowing, "bowl");
}

TEST(SurfaceMatchTest, CanTakeTheNearestPoints) {
    const Shape wall = Strip({0, 0}, {30, 0}, 100);
    const Shape narrow = Must(TranslateShape(Strip({31, 2}, {70, 15}, 40), {0, 25, 0}));
    const int edge = EdgeAt(narrow, {31, 45, 2});
    const int goal = EdgeAt(wall, {30, 50, 0});
    const auto whole = Must(MatchEdge(narrow, edge, wall, goal, {Smoothness::Tangent}));
    EXPECT_GE(EdgeAt(whole, {30, 50, 0}), 0) << "as long as the other edge";
    const auto nearest = Must(MatchEdge(narrow, edge, wall, goal, {Smoothness::Tangent, 1.0, true}));
    EXPECT_GE(EdgeAt(nearest, {30, 45, 0}), 0) << "as long as before";
    ExpectSeams({wall, nearest}, 1, Smoothness::Tangent, "nearest");
    EXPECT_FALSE(MatchEdge(wall, goal, narrow, edge, {Smoothness::Tangent, 1.0, true}).ok) << "the other edge is too short";
}

TEST(SurfaceMatchTest, SaysWhatIsWrong) {
    const Shape wall = Strip({0, 0}, {30, 0}, 40);
    const Shape other = Strip({31, 2}, {70, 15}, 40);
    const int goal = EdgeAt(wall, {30, 20, 0});
    EXPECT_FALSE(MatchEdge(other, 99, wall, goal, {}).ok);
    EXPECT_FALSE(MatchEdge(wall, goal, wall, EdgeAt(wall, {0, 20, 0}), {}).ok) << "the same face";
    EXPECT_FALSE(MatchEdge(other, EdgeAt(other, {31, 20, 2}), wall, goal, {Smoothness::Tangent, 0.0}).ok);
    const Shape corner = Must(ExtrudeLines(Must(MakeLines({Line({0, 0}, {30, 0}), Line({30, 0}, {30, 20})}, kGround)), {0, 0, 10}));
    EXPECT_FALSE(MatchEdge(corner, EdgeAt(corner, {15, 0, 10}), wall, goal, {}).ok) << "its neighbor would come apart";
    EXPECT_FALSE(MatchEdge(corner, EdgeAt(corner, {30, 0, 5}), wall, goal, {}).ok) << "not an open edge";
    const auto box = Must(KernelAdapter::MakeBox(10, 10, 10));
    EXPECT_FALSE(MatchEdge(box, 0, wall, goal, {}).ok);
}

TEST(SurfaceSmoothnessTest, GradesTheEdgesOfABody) {
    const auto box = Must(KernelAdapter::MakeBox(40, 30, 20));
    const auto seams = CheckSmoothness(std::vector{box}, {});
    ASSERT_TRUE(seams.ok) << seams.error;
    ASSERT_EQ(seams.value.size(), 12u);
    for (const auto& seam : seams.value) {
        EXPECT_EQ(seam.smoothness, Smoothness::Touching);
        EXPECT_NEAR(seam.angleDegrees, 90.0, 1.0e-6);
        EXPECT_NEAR(seam.gap, 0.0, 1.0e-9);
    }
    const auto rounded = Must(KernelAdapter::FilletEdges(box, std::vector<int>{0}, 5.0));
    int tangent = 0;
    const auto after = CheckSmoothness(std::vector{rounded}, {});
    for (const auto& seam : after.value) {
        if (seam.smoothness == Smoothness::Tangent) {
            ++tangent;
            EXPECT_NEAR(seam.bendChange, 0.2, 1.0e-4) << "from flat to a radius of 5";
        }
    }
    EXPECT_EQ(tangent, 2);
}

TEST(SurfaceSmoothnessTest, FindsGapsBetweenBodies) {
    const Shape one = Strip({0, 0}, {30, 0}, 40);
    const auto seams = SeamsWithLast({one, Strip({30.2, 0}, {60, 0}, 40)});
    ASSERT_EQ(seams.size(), 1u);
    EXPECT_FALSE(seams[0].smoothness);
    EXPECT_NEAR(seams[0].gap, 0.2, 1.0e-6);
    EXPECT_EQ(SeamsWithLast({one, Strip({31, 0}, {60, 0}, 40)}).size(), 0u) << "too far away to belong together";
    ExpectSeams({one, Strip({30, 0}, {60, 0}, 40)}, 1, Smoothness::Flowing, "one plane");
    const auto tilted = SeamsWithLast({one, Strip({30, 0}, {60, 30}, 40)});
    ASSERT_EQ(tilted.size(), 1u);
    EXPECT_NEAR(tilted[0].angleDegrees, 45.0, 1.0e-6);
}
