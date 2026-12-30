#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

using namespace spark3d::kernel;

namespace {

int FaceWhere(const Shape& body, const std::function<bool(const FaceInfo&)>& wanted) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (wanted(face)) {
            return face.index;
        }
    }
    ADD_FAILURE() << "no such face";
    return -1;
}

int EdgeWhere(const Shape& body, const std::function<bool(const EdgeInfo&)>& wanted) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(body)) {
        if (wanted(edge)) {
            return edge.index;
        }
    }
    ADD_FAILURE() << "no such edge";
    return -1;
}

bool Is(double a, double b) {
    return std::abs(a - b) < 1.0e-6;
}

bool IsUpright(const EdgeInfo& edge) {
    return Is(edge.start.x, edge.end.x) && Is(edge.start.y, edge.end.y) && !edge.closed;
}

int TopOf(const Shape& body, double z) {
    return FaceWhere(body, [z](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Plane && f.normal.z > 0.9 && Is(f.centroid.z, z); });
}

/// 100 x 60 x 20 mm with its four upright edges rounded.
Shape RoundedBlock() {
    const auto block = KernelAdapter::MakeBox(100, 60, 20).value;
    std::vector<int> upright;
    for (const auto& edge : KernelAdapter::EnumerateEdges(block)) {
        if (IsUpright(edge)) {
            upright.push_back(edge.index);
        }
    }
    return KernelAdapter::FilletEdges(block, upright, 10).value;
}

Shape Cut(const Shape& body, const Shape& tool) {
    return KernelAdapter::Boolean(body, tool, BooleanOp::Cut).value;
}

/// 100 x 60 x 20 mm with a square pocket, 10 mm deep, and three through holes, two of them alike.
Shape MachinedBlock() {
    auto body = Cut(KernelAdapter::MakeBox(100, 60, 20).value, KernelAdapter::MakeBox(30, 30, 20, {10, 15, 10}).value);
    for (const auto& [x, radius] : {std::pair{60.0, 3.0}, std::pair{75.0, 3.0}, std::pair{90.0, 5.0}}) {
        body = Cut(body, KernelAdapter::MakeCylinder(radius, 40, {{x, 30, -10}, {0, 0, 1}}).value);
    }
    return body;
}

} // namespace

TEST(RelatedItemsTest, TangentEdgesRunAroundTheCornersAndStopAtSharpOnes) {
    const auto rounded = RoundedBlock();
    const int top = EdgeWhere(rounded, [](const EdgeInfo& e) { return e.curveType == EdgeCurveType::Line && Is(e.midpoint.z, 20); });
    EXPECT_EQ(TangentEdges(rounded, top).size(), 8U); // Four lines and four arcs
    const auto sharp = KernelAdapter::MakeBox(10, 10, 10).value;
    EXPECT_EQ(TangentEdges(sharp, 3), std::vector<int>{3});
}

TEST(RelatedItemsTest, AnEdgeHasALoopOnEitherSide) {
    const auto body = MachinedBlock();
    const int rim = EdgeWhere(body, [](const EdgeInfo& e) { return Is(e.midpoint.z, 20) && Is(e.midpoint.x, 25) && e.midpoint.y < 20 && e.midpoint.y > 1; });
    const auto loops = EdgeLoops(body, rim);
    ASSERT_EQ(loops.size(), 2U); // The rim of the pocket, and the border of its wall
    EXPECT_EQ(loops[0].size(), 4U);
    EXPECT_EQ(loops[1].size(), 4U);
    EXPECT_NE(loops[0], loops[1]);
    const auto drum = KernelAdapter::MakeCylinder(5.0, 10.0, {{0, 0, 0}, {0, 0, 1}}).value;
    int seams = 0;
    for (int face = 0; face < 3; ++face) {
        for (const int edge : EdgesOfFace(drum, face)) {
            seams += spark3d::kernel::IsSeam(drum, face, edge) ? 1 : 0;
        }
    }
    EXPECT_EQ(seams, 1); // The round face has one, the flat ones have none.
    EXPECT_EQ(EdgesOfFace(body, TopOf(body, 20)).size(), 11U); // The border, the pocket and three holes
}

TEST(RelatedItemsTest, EdgesOfTheSameSizeAreFound) {
    const auto body = MachinedBlock();
    const int rim = EdgeWhere(body, [](const EdgeInfo& e) { return e.curveType == EdgeCurveType::Circle && Is(e.radius, 3); });
    EXPECT_EQ(SameSizeEdges(body, rim).size(), 4U); // Two holes with two rims each
    const int upright = EdgeWhere(body, [](const EdgeInfo& e) { return IsUpright(e) && Is(e.length, 20); });
    EXPECT_EQ(SameSizeEdges(body, upright).size(), 4U); // Not the seams of the round holes
}

TEST(RelatedItemsTest, TangentFacesGoAroundARoundedBlock) {
    const auto rounded = RoundedBlock();
    const int side = FaceWhere(rounded, [](const FaceInfo& f) { return f.normal.x > 0.9; });
    EXPECT_EQ(TangentFaces(rounded, side).size(), 8U);
    EXPECT_EQ(TangentFaces(rounded, TopOf(rounded, 20)).size(), 1U);
    EXPECT_EQ(NeighborFaces(rounded, TopOf(rounded, 20)).size(), 9U);
}

TEST(RelatedItemsTest, APocketHasItsBottomAndItsWalls) {
    const auto body = MachinedBlock();
    const auto pocket = PocketFaces(body, TopOf(body, 10));
    EXPECT_EQ(pocket.size(), 5U);
    for (const int face : pocket) {
        EXPECT_EQ(PocketFaces(body, face), pocket); // From any of its faces
    }
    EXPECT_EQ(PocketFaces(body, TopOf(body, 20)).size(), 1U); // The top is no pocket.
}

TEST(RelatedItemsTest, ARegionEndsAtItsBoundary) {
    const auto body = MachinedBlock();
    const std::array boundary{TopOf(body, 20)};
    EXPECT_EQ(RegionFaces(body, TopOf(body, 10), boundary).size(), 6U); // The pocket and the top
    EXPECT_EQ(RegionFaces(body, TopOf(body, 10), {}).size(), KernelAdapter::EnumerateFaces(body).size());
}

TEST(RelatedItemsTest, HolesOfTheSameRadiusAreFoundButNotPins) {
    const auto pin = KernelAdapter::MakeCylinder(3, 20, {{25, 30, 10}, {0, 0, 1}}).value;
    const auto body = KernelAdapter::Boolean(MachinedBlock(), pin, BooleanOp::Fuse).value;
    const int hole = FaceWhere(body, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder && Is(f.centroid.x, 60); });
    const int round = FaceWhere(body, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder && Is(f.centroid.x, 25); });
    EXPECT_EQ(SameSizeFaces(body, hole).size(), 2U);
    EXPECT_EQ(SameSizeFaces(body, round).size(), 1U);
}

TEST(RelatedItemsTest, BodiesAreComparedWhereverTheyLie) {
    const auto body = MachinedBlock();
    const auto turned = RotateShape(TranslateShape(body, {200, -30, 5}).value, {{1, 2, 3}, {0.6, 0, 0.8}}, 33);
    ASSERT_TRUE(turned) << turned.error;
    EXPECT_TRUE(IsSameShape(body, turned.value));
    EXPECT_TRUE(IsSameShape(body, MachinedBlock())); // Modeled a second time
    const auto cube = KernelAdapter::MakeBox(20, 20, 20).value;
    const auto bar = KernelAdapter::MakeBox(10, 10, 80).value;
    EXPECT_FALSE(IsSameShape(cube, bar));
    EXPECT_TRUE(IsSameVolume(cube, bar));
    EXPECT_FALSE(IsSameVolume(cube, body));
}

TEST(RelatedItemsTest, AnEdgeGrowsToItsChainAndThenToItsLoops) {
    const auto cube = KernelAdapter::MakeBox(20, 20, 20).value;
    const auto steps = EdgeChains(cube, 3);
    ASSERT_EQ(steps.size(), 3U); // The edge alone, and the borders of its two faces
    EXPECT_EQ(steps[0], std::vector<int>{3});
    EXPECT_EQ(steps[1].size(), 4U);
    EXPECT_EQ(steps[2].size(), 4U);
    const auto drum = KernelAdapter::MakeCylinder(5.0, 10.0, {{0, 0, 0}, {0, 0, 1}}).value;
    const int rim = EdgeWhere(drum, [](const EdgeInfo& e) { return Is(e.radius, 5); });
    const auto round = EdgeChains(drum, rim);
    ASSERT_FALSE(round.empty());
    EXPECT_EQ(round[0], std::vector<int>{rim}); // The loop of the flat face is the same, so it does not come again
    EXPECT_EQ(std::count(round.begin(), round.end(), round[0]), 1);
}

TEST(RelatedItemsTest, ItemsThatDoNotExistHaveNoRelatives) {
    const auto cube = KernelAdapter::MakeBox(20, 20, 20).value;
    EXPECT_TRUE(TangentEdges(cube, 12).empty());
    EXPECT_TRUE(EdgeLoops(cube, -1).empty());
    EXPECT_TRUE(TangentFaces(cube, 6).empty());
    EXPECT_TRUE(SameSizeFaces({}, 0).empty());
    EXPECT_FALSE(IsSameShape(cube, {}));
}
