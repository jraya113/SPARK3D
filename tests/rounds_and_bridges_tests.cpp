// Edge sets, all rounds and full rounds of a Fillet, and lofts that begin or end at faces.
#include "sketch_model_fixture.hpp"
#include "spark3d/kernel/shape_placement.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

class RoundsAndBridgesTest : public SketchModelTest {
protected:
    using SketchModelTest::On;
    static FeatureNode On(FeatureType type, const std::string& body) { return From(type, {}, body); }
    std::string EdgeAt(const std::string& body, Vec3 at) {
        for (const auto& e : session.ListEdges(body)) {
            const auto& m = e.info.midpoint;
            if (std::abs(m.x - at.x) + std::abs(m.y - at.y) + std::abs(m.z - at.z) < 1e-6) {
                return e.id;
            }
        }
        ADD_FAILURE() << "no such edge";
        return {};
    }
    std::string Facing(const std::string& body, Vec3 way) {
        return FaceWhere(body, [&](const auto& face) { return face.normal.x * way.x + face.normal.y * way.y + face.normal.z * way.z > 0.99; });
    }
    std::string BoxAt(Vec2 a, Vec2 b, double from, double height) {
        FeatureNode f = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Rect(a, b), StandardPlane::XY, from));
        f.parameters = {{param::kDistance, height}};
        return session.GetFeature(Add(f))->outputBodyId;
    }
    /// The cross-section of a body just above `z`.
    double AreaAt(const std::string& body, double z) {
        constexpr double kThin = 1e-3;
        const auto slab = kernel::KernelAdapter::MakeBox(400, 400, kThin);
        const auto placed = kernel::TranslateShape(slab.value, {-200, -200, z});
        const auto part = kernel::KernelAdapter::Boolean(session.GetBodyShape(body).value, placed.value, kernel::BooleanOp::Common);
        EXPECT_TRUE(part) << part.error;
        return part ? kernel::KernelAdapter::ComputeVolume(part.value).value / kThin : 0.0;
    }
    /// A loft from the top of `lower`, to the bottom of `upper` when that is given.
    FeatureNode Bridge(const std::string& lower, const std::string& upper, double weight) {
        FeatureNode f = From(FeatureType::LoftSketch, {});
        f.toolBodyId = lower;
        f.toolFaceId = Facing(lower, {0, 0, 1});
        f.parameters = {{param::kStartWeight, weight}};
        if (!upper.empty()) {
            f.toolBodyIds = {upper};
            f.targetFaceId = Facing(upper, {0, 0, -1});
            f.parameters[param::kEndWeight] = weight;
        }
        return f;
    }
};

constexpr double kCorner = 1 - kPi / 4; // What a radius of 1 takes from an edge at a right angle

TEST_F(RoundsAndBridgesTest, EdgeSetsHaveTheirOwnRadius) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = On(FeatureType::Fillet, body);
    f.targetEdgeIds = {EdgeAt(body, {0, 0, 5}), EdgeAt(body, {40, 0, 5}), EdgeAt(body, {40, 40, 5}), EdgeAt(body, {0, 40, 5})};
    f.parameters = {{param::kRadius, 1}, {param::kSetEdges[0], 1}, {param::kSetRadius[0], 3}, {param::kSetEdges[1], 1}, {param::kSetRadius[1], 5}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 16000 - 10 * kCorner * (1 + 1 + 9 + 25), 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kSetRadius[1], 2).ok);
    EXPECT_NEAR(Volume(body), 16000 - 10 * kCorner * (1 + 1 + 9 + 4), 1e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kSetRadius[1], 0).ok);
    EXPECT_FALSE(session.SetParameter(id, param::kSetEdges[1], 9).ok) << "there are not that many edges";
    EXPECT_FALSE(session.SetParameter(id, param::kSmooth, 1).ok) << "smooth curvature has one radius";
}

TEST_F(RoundsAndBridgesTest, AllRoundsAndAllFillets) {
    const auto body = Box(40, 40, 10);
    FeatureNode pocket = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Rect({0, 10}, {40, 20}), StandardPlane::XY, 5), body);
    pocket.parameters = {{param::kDistance, 5}};
    pocket.booleanOp = kernel::BooleanOp::Cut;
    Add(pocket);
    const double before = Volume(body);
    FeatureNode f = On(FeatureType::Fillet, body);
    f.parameters = {{param::kRadius, 1}, {param::kAllFillets, 1}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), before + 2 * 40 * kCorner, 1e-3) << "the two corners at the bottom of the groove";
    ASSERT_TRUE(session.SetParameter(id, param::kAllRounds, 1).ok);
    EXPECT_LT(Volume(body), before - 50);
    ASSERT_TRUE(session.SetParameter(id, param::kAllFillets, 0).ok);
    FeatureNode none = From(FeatureType::Fillet, {}, Box(5, 5, 5));
    none.parameters = {{param::kRadius, 1}, {param::kAllFillets, 1}};
    EXPECT_FALSE(session.AddFeature(none).ok) << "a box has no inner corner";
}

TEST_F(RoundsAndBridgesTest, FullRoundTopOfAPlate) {
    const auto body = Box(40, 10, 20);
    FeatureNode f = On(FeatureType::Fillet, body);
    f.targetFaceIds = {Facing(body, {0, -1, 0}), Facing(body, {0, 0, 1}), Facing(body, {0, 1, 0})};
    f.parameters = {{param::kMiddleFaces, 1}, {param::kSideFaces, 1}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 40 * (10 * 15 + kPi * 25 / 2), 1e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kSideFaces, 2).ok);
}

TEST_F(RoundsAndBridgesTest, SmoothEdges) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = On(FeatureType::Fillet, body);
    f.targetEdgeIds = {EdgeAt(body, {20, 0, 10})};
    f.parameters = {{param::kRadius, 4}, {param::kSmooth, 1}};
    Add(f);
    const double taken = 16000 - Volume(body);
    EXPECT_GT(taken, 0.3 * 40 * 16 * kCorner);
    EXPECT_LT(taken, 40 * 16 * kCorner) << "it stays closer to the corner than a circle";
}

TEST_F(RoundsAndBridgesTest, LoftBridgesTwoBodies) {
    const auto lower = BoxAt({-10, -10}, {10, 10}, 0, 10);
    const auto upper = BoxAt({-10, -10}, {10, 10}, 40, 10);
    const auto straight = session.GetFeature(Add(Bridge(lower, upper, 1)))->outputBodyId;
    EXPECT_NEAR(Volume(straight), 20 * 20 * 30, 1e-3);
    ASSERT_TRUE(session.Undo().ok);

    const auto aside = BoxAt({5, -8}, {25, 8}, 60, 10);
    const auto id = Add(Bridge(lower, aside, 1));
    const auto bent = session.GetFeature(id)->outputBodyId;
    EXPECT_NEAR(AreaAt(bent, 10), 400, 1e-2);
    EXPECT_NEAR(AreaAt(bent, 60 - 1e-3), 320, 1e-2);
    ASSERT_TRUE(session.SetParameter(id, param::kEndWeight, 2).ok);

    FeatureNode join = From(FeatureType::CombineBodies, {}, lower);
    join.toolBodyIds = {bent, aside};
    Add(join);
    EXPECT_EQ(session.ListBodies().size(), 2u) << "one bridge, and the box that is left from before";
}

TEST_F(RoundsAndBridgesTest, LoftGoesOnFromLeaningAndRoundFaces) {
    // A frustum that gets 5 degrees smaller on each side
    FeatureNode cone = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Rect({-20, -15}, {20, 15})));
    cone.parameters = {{param::kDistance, 20}, {param::kTaperDeg, 5}};
    const auto foot = session.GetFeature(Add(cone))->outputBodyId;
    const double lean = std::tan(5 * kPi / 180);
    const auto area = [&](double z) { return (40 - 2 * z * lean) * (30 - 2 * z * lean); };
    FeatureNode f = Bridge(foot, {}, 1);
    f.referenceFeatureIds = {Sketch(Drawing().Rect({-20, -20}, {20, 20}), StandardPlane::XY, 60)};
    const auto body = session.GetFeature(Add(f))->outputBodyId;
    const double slope = (AreaAt(body, 20.05) - AreaAt(body, 20)) / 0.05;
    EXPECT_NEAR(slope, (area(20.05) - area(20)) / 0.05, 0.25) << "it keeps getting smaller at first";
    EXPECT_NEAR(AreaAt(body, 20), area(20), 1e-2);

    FeatureNode free = f;
    free.parameters.clear();
    const auto plain = session.GetFeature(Add(free))->outputBodyId;
    EXPECT_GT((AreaAt(plain, 20.05) - AreaAt(plain, 20)) / 0.05, 1.0) << "without the condition it grows at once";

    FeatureNode post = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Circle({100, 0}, 10)));
    post.parameters = {{param::kDistance, 20}};
    const auto round = session.GetFeature(Add(post))->outputBodyId;
    FeatureNode g = Bridge(round, {}, 1);
    g.referenceFeatureIds = {Sketch(Drawing().Rect({85, -15}, {115, 15}), StandardPlane::XY, 60)};
    const auto trunk = session.GetFeature(Add(g))->outputBodyId;
    EXPECT_NEAR(AreaAt(trunk, 20), kPi * 100, 0.05);
    EXPECT_NEAR((AreaAt(trunk, 20.05) - AreaAt(trunk, 20)) / 0.05, 0, 0.5);
    g.targetBodyId = round;
    const double before = Volume(round);
    Add(g);
    EXPECT_NEAR(Volume(round), before + Volume(trunk), 0.5) << "it can join the body where it begins";
}

TEST_F(RoundsAndBridgesTest, LoftRefusesOtherFaces) {
    const auto lower = BoxAt({-10, -10}, {10, 10}, 0, 10);
    FeatureNode f = Bridge(lower, {}, 1);
    f.referenceFeatureIds = {Sketch(Drawing().Rect({-5, -5}, {5, 5}), StandardPlane::XY, -20)};
    const auto below = session.AddFeature(f);
    EXPECT_FALSE(below.ok) << "it would lead back through the body";
    FeatureNode post = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Circle({100, 0}, 10)));
    post.parameters = {{param::kDistance, 20}};
    const auto round = session.GetFeature(Add(post))->outputBodyId;
    f.toolBodyId = round;
    f.toolFaceId = FaceWhere(round, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    EXPECT_FALSE(session.AddFeature(f).ok) << "only flat faces";
}

} // namespace
