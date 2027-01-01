// The same fastener in several holes that the user picks.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/fastener_places.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/generated_parts.hpp"

#include <initializer_list>

namespace spark3d::tests {
namespace {

class FastenerPlacesTest : public SketchModelTest {
protected:
    void SetUp() override {
        lower = Box(80, 40, 20);
        upper = Box(80, 40, 10, {0, 0, 20});
    }
    void Drill(const std::string& body, double x, double diameter, double from, double height) {
        FeatureNode rod;
        rod.type = FeatureType::Cylinder;
        rod.origin = {x, 20, from};
        rod.parameters = {{"height", height}, {"radius", 0.5 * diameter}};
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = body;
        cut.toolBodyIds = {session.GetFeature(Add(rod))->outputBodyId};
        cut.booleanOp = BooleanOp::Cut;
        Add(cut);
    }
    /// Holes of 9 mm through both plates
    void DrillBoth(std::initializer_list<double> places) {
        for (const double x : places) {
            Drill(lower, x, 9.0, -1, 22);
            Drill(upper, x, 9.0, 19, 12);
        }
    }
    FastenerPick Rim(const std::string& body, double x, double z, double radius = 4.5) const {
        for (const auto& edge : session.ListEdges(body)) {
            const auto& c = edge.info.center;
            if (std::abs(edge.info.radius - radius) < 1e-6 && std::abs(c.x - x) < 1e-3 && std::abs(c.z - z) < 1e-3) {
                return {body, edge.id};
            }
        }
        ADD_FAILURE() << "no rim at " << x << ", " << z;
        return {};
    }
    FastenerPick WallAt(const std::string& body, double x) const {
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder && std::abs(face.info.centroid.x - x) < 1e-3) {
                return {body, face.id};
            }
        }
        ADD_FAILURE() << "no wall at " << x;
        return {};
    }
    static FeatureNode Choices() {
        FeatureNode f;
        f.type = FeatureType::BoltedJoint;
        f.name = "Bolted Joint";
        f.parameters = {{param::kDiameter, 8.0}};
        return f;
    }
    void ExpectWorks(const JointsInHoles& made, std::size_t screws) {
        const std::size_t before = session.ListBodies().size();
        const auto added = session.AddFeatures(made.joints);
        ASSERT_TRUE(added.ok) << added.error;
        EXPECT_EQ(session.ListBodies().size(), before + 4 * screws) << "a bolt, two washers and a nut in each";
    }

    std::string lower;
    std::string upper;
};

TEST_F(FastenerPlacesTest, HolesOnOneFaceAreOneJoint) {
    DrillBoth({15, 40, 65});
    const double before = Volume(lower);
    const auto made = BoltedJointsIn(session, Choices(), {Rim(upper, 15, 30), Rim(upper, 40, 30), WallAt(upper, 65)});
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.joints.size(), 1U);
    EXPECT_EQ(made.value.bolts, 3);
    EXPECT_EQ(made.value.joints[0].targetBodyId, upper);
    EXPECT_EQ(made.value.joints[0].targetFaceIds.size(), 3U);
    EXPECT_EQ(made.value.joints[0].toolBodyIds, std::vector<std::string>{lower});
    ExpectWorks(made.value, 3);
    EXPECT_NEAR(Volume(lower), before, 1e-6) << "the holes are there already";
}

TEST_F(FastenerPlacesTest, EachHoleGetsOneScrew) {
    DrillBoth({15, 65});
    // Both ends of a hole, its wall, and the hole in the plate below it
    const auto made = BoltedJointsIn(session, Choices(), {Rim(upper, 15, 30), Rim(upper, 15, 20), WallAt(upper, 15), Rim(lower, 15, 0)});
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(made.value.bolts, 1);
    ExpectWorks(made.value, 1);

    const auto next = BoltedJointsIn(session, Choices(), {Rim(upper, 15, 30), Rim(upper, 65, 30)});
    ASSERT_TRUE(next) << next.error;
    EXPECT_EQ(next.value.bolts, 1);
    EXPECT_EQ(next.value.filled, 1);
    ExpectWorks(next.value, 1);
    EXPECT_FALSE(BoltedJointsIn(session, Choices(), {Rim(upper, 15, 30), Rim(upper, 65, 30)}));
}

TEST_F(FastenerPlacesTest, TheHeadGoesToThePickedEnd) {
    DrillBoth({15, 65});
    const auto made = BoltedJointsIn(session, Choices(), {Rim(upper, 15, 30), Rim(lower, 65, 0)});
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.joints.size(), 2U) << "heads on two faces";
    EXPECT_EQ(made.value.joints[0].targetBodyId, upper);
    EXPECT_EQ(made.value.joints[1].targetBodyId, lower);
    EXPECT_EQ(made.value.joints[1].toolBodyIds, std::vector<std::string>{upper});
    ExpectWorks(made.value, 2);
    const auto box = session.GetBodyBoundingBox(session.ListFeatures().back().outputBodyId).value;
    EXPECT_LT(box.min.z, -5.0) << "the head hangs below";
}

TEST_F(FastenerPlacesTest, AWallKeepsTheFaceThatWasChosen) {
    DrillBoth({15});
    auto choices = Choices();
    const auto up = BoltedJointsIn(session, choices, {WallAt(upper, 15)});
    ASSERT_TRUE(up) << up.error;
    choices.targetBodyId = upper;
    for (const auto& face : session.ListFaces(upper)) {
        if (face.info.normal.z < -0.99 && face.info.surfaceType == kernel::FaceSurfaceType::Plane) {
            choices.targetFaceId = face.id;
        }
    }
    const auto down = BoltedJointsIn(session, choices, {WallAt(upper, 15)});
    ASSERT_TRUE(down) << down.error;
    EXPECT_NE(up.value.joints[0].targetFaceId, choices.targetFaceId);
    EXPECT_EQ(down.value.joints[0].targetFaceId, choices.targetFaceId);
}

TEST_F(FastenerPlacesTest, OnlyPartsThatLieOnEachOtherAreHeld) {
    DrillBoth({15});
    const auto floor = Box(80, 40, 10, {0, 0, -100});
    const auto made = BoltedJointsIn(session, Choices(), {Rim(upper, 15, 30)});
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(made.value.joints[0].toolBodyIds, std::vector<std::string>{lower});
    // The user can say which ones.
    auto choices = Choices();
    choices.toolBodyIds = {lower, floor};
    const auto all = BoltedJointsIn(session, choices, {Rim(upper, 15, 30)});
    ASSERT_TRUE(all) << all.error;
    EXPECT_EQ(all.value.joints[0].toolBodyIds.size(), 2U);
}

TEST_F(FastenerPlacesTest, ACounterboreGivesTheHoleAtItsFloor) {
    DrillBoth({40});
    Drill(upper, 40, 15.0, 25, 6);
    EXPECT_NEAR(HoleDiameter(session, Rim(upper, 40, 30, 7.5)).value_or(0), 9.0, 1e-6);
    EXPECT_NEAR(HoleDiameter(session, Rim(upper, 40, 25)).value_or(0), 9.0, 1e-6);
    auto choices = Choices();
    choices.parameters[param::kKind] = static_cast<double>(generators::BoltHead::Socket);
    choices.parameters[param::kHeadWasher] = 0.0;
    const auto made = BoltedJointsIn(session, choices, {Rim(upper, 40, 30, 7.5)});
    ASSERT_TRUE(made) << made.error;
    ASSERT_TRUE(session.AddFeatures(made.value.joints).ok);
    EXPECT_LT(session.GetBodyBoundingBox(session.ListFeatures().back().outputBodyId).value.max.z, 34.0) << "the head sits in the bore";
}

TEST_F(FastenerPlacesTest, EveryEdgeAndTheWallMeanTheSameHole) {
    DrillBoth({15, 40});
    const std::vector<FastenerPick> picks{Rim(upper, 15, 30), Rim(upper, 40, 30)};
    EXPECT_EQ(PickOfSameHole(session, picks, Rim(upper, 40, 20)), 1U) << "the other end of the hole";
    EXPECT_FALSE(PickOfSameHole(session, picks, Rim(lower, 40, 20))) << "a hole of another body";
    EXPECT_FALSE(PickOfSameHole(session, {picks[0]}, picks[1]));
}

TEST_F(FastenerPlacesTest, WhatIsNoHoleIsLeftOut) {
    DrillBoth({15});
    std::string straight;
    for (const auto& edge : session.ListEdges(upper)) {
        straight = edge.info.curveType == kernel::EdgeCurveType::Line ? edge.id : straight;
    }
    EXPECT_FALSE(HoleDiameter(session, {upper, straight}));
    EXPECT_FALSE(BoltedJointsIn(session, Choices(), {{upper, straight}}));
    EXPECT_FALSE(BoltedJointsIn(session, Choices(), {}));
    const auto made = BoltedJointsIn(session, Choices(), {{upper, straight}, Rim(upper, 15, 30)});
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(made.value.bolts, 1);
    EXPECT_EQ(BoltForHole(9.0), generators::FindBoltSize(8.0));
    EXPECT_EQ(BoltForHole(200.0), nullptr);
}

TEST_F(FastenerPlacesTest, EqualPlacesAreOnTheSameLevel) {
    DrillBoth({15, 40});
    Drill(upper, 65, 6.6, 19, 12);
    const auto rims = EqualPlaces(session, Rim(upper, 15, 30));
    ASSERT_EQ(rims.size(), 2U);
    EXPECT_EQ(rims[0].itemId, Rim(upper, 15, 30).itemId);
    EXPECT_EQ(rims[1].itemId, Rim(upper, 40, 30).itemId);
    EXPECT_EQ(EqualPlaces(session, WallAt(upper, 15)).size(), 2U);
    EXPECT_EQ(EqualPlaces(session, WallAt(upper, 65)).size(), 1U);
}

TEST_F(FastenerPlacesTest, LengthsAreForEachPlace) {
    DrillBoth({15});
    Drill(upper, 65, 9.0, 19, 12);
    Drill(lower, 65, 6.8, 5, 16); // A threaded hole that ends in the plate
    const std::vector<kernel::Plane3> places{{{15, 20, 30}, {0, 0, 1}, {1, 0, 0}}, {{65, 20, 30}, {0, 0, 1}, {1, 0, 0}}};
    const generators::LibraryItem screw{"iso-4017", "M8", 0.0};
    const auto lengths = LengthsForParts(session, screw, places);
    ASSERT_EQ(lengths.size(), 2U);
    EXPECT_EQ(lengths[0], LengthForParts(session, screw, places[0]));
    EXPECT_EQ(lengths[1], LengthForParts(session, screw, places[1]));
    EXPECT_GT(lengths[0].value(), lengths[1].value());
}

} // namespace
} // namespace spark3d::tests
